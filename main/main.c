#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

#include "ea_log.h"
#include "prov.h"
#include "display.h"
#include "device_client.h"
#include "ea_crc32.h"
#include "esp_heap_caps.h"

static const char *TAG = "main";

#define ALBUM_APP_TASK_STACK_SIZE 8192
#define ALBUM_APP_TASK_PRIORITY 5
#define ALBUM_APP_TASK_CORE 1

#define BUTTON_TASK_STACK_SIZE 4096
#define BUTTON_TASK_PRIORITY 4
#define BUTTON_TASK_CORE 0

/**
 * @brief 按钮GPIO配置
 *
 * 注意：短按/长按时间阈值后续会在按钮事件处理中统一管理
 */
#define BUTTON_GPIO_NUM GPIO_NUM_0
#define BUTTON_WHITE_GPIO_NUM GPIO_NUM_4
#define BUTTON_LONG_PRESS_TIME_MS 3000  /**< 长按触发时间阈值（毫秒） */
#define BUTTON_SHORT_PRESS_TIME_MS 50   /**< 短按消抖时间（毫秒），防止抖动误触 */
#define BUTTON_POLL_INTERVAL_MS 50     /**< 按钮轮询间隔（毫秒） */

#ifndef CONFIG_EA_REGISTER_RETRY_MS
#define CONFIG_EA_REGISTER_RETRY_MS 5000
#endif

#ifndef CONFIG_EA_HEARTBEAT_INTERVAL_MS
#define CONFIG_EA_HEARTBEAT_INTERVAL_MS 3000
#endif

#define DEVICE_EINK_REFRESH_INTERVAL_MS 20000
#define DISPLAY_ANTI_BURN_INTERVAL_MS (4ULL * 60ULL * 60ULL * 1000ULL)

#define DISPLAY_TASK_MAX_RETRIES 3

static void album_app_task(void *pvParameters);
static void button_task(void *pvParameters);

static void device_register_task(void *pvParameters);

/**
 * @brief 按钮事件类型
 */
typedef enum {
    BUTTON_EVENT_NONE = 0,
    BUTTON_EVENT_PRESSED,        /**< 按钮按下 */
    BUTTON_EVENT_SHORT_PRESS,    /**< 短按释放（按下后短于长按阈值） */
    BUTTON_EVENT_LONG_PRESS,     /**< 长按释放（按下后达到长按阈值） */
    BUTTON_EVENT_WHITE_REFRESH,  /**< GPIO4按下触发白刷 */
} button_event_t;

/**
 * @brief 全局按钮事件标志
 */
static volatile button_event_t s_button_event = BUTTON_EVENT_NONE;

/**
 * @brief 注册任务运行标志，避免重复创建
 */
static bool s_device_register_task_started = false;
static int64_t s_last_whitening_ms = 0;

/**
 * @brief 显示配网信息
 *
 * 在屏幕上显示：
 *   - 标题
 *   - 操作指引
 *   - WiFi SSID
 *   - 密码
 *   - 配网地址
 */
static void display_provisioning_info(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(119, 28, "ZYE ALBUM", 3, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(110, 84, "WIFI SETUP", 3, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    display_draw_hline(24, 132, 376, DISPLAY_COLOR_BLACK);

    display_draw_text_5x7(24, 156, "SSID:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(120, 156, CONFIG_EA_PROV_AP_SSID, 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_text_5x7(24, 204, "PASS:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(120, 204, CONFIG_EA_PROV_AP_PASSWORD, 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_text_5x7(24, 252, "WEB:", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(120, 252, "192.168.4.1", 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(24, 316, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(24, 340, "OPEN WEB PAGE", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(24, 388, "LONG PRESS 3S", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
    ESP_LOGI(TAG, "Provisioning info displayed");
}

/**
 * @brief 显示连接成功信息
 */
static void display_success_info(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(119, 92, "ZYE ALBUM", 3, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(24, 176, 376, DISPLAY_COLOR_GREEN);
    display_draw_text_5x7(44, 220, "WIFI CONNECTED", 2, DISPLAY_COLOR_GREEN, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
    ESP_LOGI(TAG, "Success info displayed");
}

/**
 * @brief 显示设备验证码信息
 *
 * @param verify_code 6位验证码字符串
 */
static void display_verify_code_info(const char *verify_code)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(74, 44, "DEVICE NOT PAIRED", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_hline(24, 108, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(30, 144, "VERIFY CODE", 3, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    if (verify_code != NULL && verify_code[0] != '\0') {
        display_draw_text_5x7(110, 224, verify_code, 4, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
    } else {
        display_draw_text_5x7(86, 224, "------", 4, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
    }

    display_draw_hline(24, 334, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(24, 364, "OPEN APP TO BIND", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }

    ESP_LOGI(TAG, "Verify code displayed: %s", (verify_code != NULL) ? verify_code : "<null>");
}

/**
 * @brief 显示SN不一致错误提示
 */
static void display_sn_mismatch_info(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_fill_screen failed: %d", err);
        return;
    }

    display_draw_text_5x7(50, 84, "DEVICE ID MISMATCH", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
    display_draw_hline(24, 142, 376, DISPLAY_COLOR_BLACK);
    display_draw_text_5x7(32, 178, "SN NOT MATCH SERVER", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text_5x7(58, 220, "CHECK DEVICE SN", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
}

/**
 * @brief 将服务端调色板字节转换为设备端display_color_t
 *
 * 服务端调色板：BLACK=0x00, WHITE=0xFF, YELLOW=0xFC,
 *               RED=0xE0, BLUE=0x03, GREEN=0x1C
 * 设备端调色板：BLACK=0x00, WHITE=0x11, YELLOW=0x22,
 *               RED=0x33, BLUE=0x55, GREEN=0x66
 */
static display_color_t stream_to_display_color(uint8_t pixel)
{
    switch (pixel) {
        case 0x00: return DISPLAY_COLOR_BLACK;
        case 0xFF: return DISPLAY_COLOR_WHITE;
        case 0xFC: return DISPLAY_COLOR_YELLOW;
        case 0xE0: return DISPLAY_COLOR_RED;
        case 0x03: return DISPLAY_COLOR_BLUE;
        case 0x1C: return DISPLAY_COLOR_GREEN;
        default:   return DISPLAY_COLOR_WHITE;
    }
}

/**
 * @brief 将服务端像素流转换为设备端帧缓冲格式
 *
 * @param frame_buf 帧缓冲区
 * @param stream_data 服务端原始像素流
 * @param pixel_count 像素总数
 */
static void convert_stream_to_framebuffer(uint8_t *frame_buf,
                                          const uint8_t *stream_data,
                                          size_t pixel_count)
{
    for (size_t i = 0; i < pixel_count; i++) {
        frame_buf[i] = (uint8_t)stream_to_display_color(stream_data[i]);
    }
}

/**
 * @brief 按周期执行防烧屏白刷
 *
 * 每4小时执行一次全屏白刷，然后继续显示业务画面。
 */
static void display_run_anti_burn_cycle_if_needed(void)
{
    int64_t now_ms = esp_timer_get_time() / 1000;

    if (s_last_whitening_ms == 0) {
        s_last_whitening_ms = now_ms;
        return;
    }

    if ((now_ms - s_last_whitening_ms) < (int64_t)DISPLAY_ANTI_BURN_INTERVAL_MS) {
        return;
    }

    ESP_LOGI(TAG, "Anti-burn cycle triggered, refreshing full white screen");
    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGW(TAG, "Anti-burn white refresh failed: %d", err);
        return;
    }

    s_last_whitening_ms = now_ms;
    ESP_LOGI(TAG, "Anti-burn white refresh completed");
}

/**
 * @brief 立即执行一次全白刷新
 */
static void display_force_white_refresh(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed before force white refresh");
        return;
    }

    ea_err_t err = display_fill_screen(DISPLAY_COLOR_WHITE, true);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Force white refresh failed: %d", err);
        return;
    }

    s_last_whitening_ms = esp_timer_get_time() / 1000;
    ESP_LOGI(TAG, "Force white refresh completed");
}

/**
 * @brief 处理显示任务：下载分块数据并刷新屏幕
 *
 * @param task 显示任务信息
 *
 * 流程：获取详情 -> 逐块下载+CRC校验 -> 写入帧缓冲 -> 刷新屏幕 -> 确认完成
 */
static void device_client_process_display_task(const display_task_info_t *task)
{
    if (task == NULL || task->display_code[0] == '\0') {
        return;
    }

    const uint16_t panel_width = CONFIG_EA_DISPLAY_WIDTH;
    const uint16_t panel_height = CONFIG_EA_DISPLAY_HEIGHT;
    const size_t framebuffer_size = (size_t)panel_width * panel_height;

    ESP_LOGI(TAG, "Processing display task: code=%s %dx%d blocks=%d total=%d",
             task->display_code, task->width, task->height,
             task->block_count, task->total_size);

    if (task->total_size > framebuffer_size || task->total_size == 0) {
        ESP_LOGE(TAG, "Invalid total_size=%d (panel=%u)", task->total_size, (unsigned)framebuffer_size);
        return;
    }

    display_task_info_t detail;
    ea_err_t err = device_client_fetch_display_info(task->display_code, &detail);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Fetch display info failed: %d", err);
        return;
    }

    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed before getting framebuffer");
        return;
    }

    display_run_anti_burn_cycle_if_needed();

    uint8_t *frame_buf = display_get_framebuffer();
    if (frame_buf == NULL) {
        ESP_LOGE(TAG, "Frame buffer not available");
        return;
    }

    memset(frame_buf, DISPLAY_COLOR_WHITE, framebuffer_size);

    size_t total_downloaded = 0;

    for (int i = 0; i < detail.block_count; i++) {
        size_t block_len = 0;
        int retry_count = 0;
        bool block_ok = false;

        size_t max_copy = framebuffer_size - (size_t)detail.blocks[i].offset;
        size_t expected_len = (size_t)detail.blocks[i].length;

        if (expected_len > max_copy) {
            ESP_LOGE(TAG, "Block %d overflow: offset=%u len=%u max=%u",
                     i, (unsigned)detail.blocks[i].offset, (unsigned)expected_len, (unsigned)max_copy);
            return;
        }

        uint8_t *block_buf = heap_caps_malloc(expected_len, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (block_buf == NULL) {
            ESP_LOGE(TAG, "Block %d alloc failed (%u bytes)", i, (unsigned)expected_len);
            return;
        }

        while (retry_count < DISPLAY_TASK_MAX_RETRIES && !block_ok) {
            block_len = 0;
            err = device_client_download_block(detail.display_code, i,
                                              block_buf, expected_len, &block_len);
            if (err != EA_OK) {
                retry_count++;
                ESP_LOGW(TAG, "Block %d download failed (retry %d/%d): %d",
                         i, retry_count, DISPLAY_TASK_MAX_RETRIES, err);
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            block_ok = true;
        }

        if (!block_ok) {
            ESP_LOGE(TAG, "Block %d download failed after %d retries", i, DISPLAY_TASK_MAX_RETRIES);
            heap_caps_free(block_buf);
            return;
        }

        if (block_len != expected_len) {
            ESP_LOGE(TAG, "Block %d length mismatch: actual=%u expected=%u",
                     i, (unsigned)block_len, (unsigned)expected_len);
            heap_caps_free(block_buf);
            return;
        }

        uint32_t calc_crc32 = ea_crc32(block_buf, block_len);
        if (calc_crc32 != detail.blocks[i].crc32) {
            ESP_LOGE(TAG, "Block %d CRC mismatch: calc=0x%08X expected=0x%08X",
                     i, calc_crc32, detail.blocks[i].crc32);
            heap_caps_free(block_buf);
            return;
        }

        memcpy(frame_buf + detail.blocks[i].offset, block_buf, block_len);
        heap_caps_free(block_buf);
        total_downloaded += block_len;

        err = device_client_complete_block(detail.display_code, i);
        if (err != EA_OK) {
            ESP_LOGW(TAG, "Block %d complete report failed: %d", i, err);
        }

        ESP_LOGI(TAG, "Block %d/%d downloaded, offset=%u len=%u total=%u",
                 i, detail.block_count - 1,
                 (unsigned)detail.blocks[i].offset, (unsigned)block_len,
                 (unsigned)total_downloaded);
    }

    /* 服务端字节流转为设备端帧缓冲格式（按整帧像素转换） */
    convert_stream_to_framebuffer(frame_buf, frame_buf, framebuffer_size);

    display_rotation_t rotation = DISPLAY_ROTATION_0;
    if (task->width > task->height) {
        rotation = DISPLAY_ROTATION_90;
        ESP_LOGI(TAG, "Landscape image (%dx%d), rotating 90 degrees",
                 task->width, task->height);
    } else {
        ESP_LOGI(TAG, "Portrait image (%dx%d), no rotation",
                 task->width, task->height);
    }

    display_frame_desc_t frame = {
        .data = frame_buf,
        .length = framebuffer_size,
        .width = (uint16_t)task->width,
        .height = (uint16_t)task->height,
        .full_refresh = true,
        .rotation = rotation,
    };

    err = display_refresh_sync(&frame, 60000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Display refresh failed: %d", err);
        return;
    }

    ESP_LOGI(TAG, "Display refresh completed for task: %s", detail.display_code);

    err = device_client_complete_display(detail.display_code);
    if (err != EA_OK) {
        ESP_LOGW(TAG, "Complete display task failed: %d", err);
    } else {
        ESP_LOGI(TAG, "Display task completed: %s", detail.display_code);
    }
}

/**
 * @brief 统一心跳任务
 *
 * 流程：
 * 1) NVS已有deviceCode -> 静默进入心跳轮询（不刷Success页）
 * 2) 首次心跳判断注册状态
 * 3) 未注册 -> register获取验证码 -> 显示验证码页
 * 4) 每20秒心跳一次，检查状态/验证码/任务变化
 * 5) 已注册且有心跳任务 -> 进入显示任务流程（后续阶段实现）
 */
static void device_register_task(void *pvParameters)
{
    (void)pvParameters;

    device_client_info_t info;
    char last_verify_code[7] = {0};
    bool is_paired = false;
    bool need_display_pair_success = false;

    ESP_LOGI(TAG, "Device main task started");

#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
    ESP_LOGI(TAG, "device_reg stack watermark before loop: %u words",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif

    char stored_device_code[32] = {0};
    if (device_client_load_device_code(stored_device_code, sizeof(stored_device_code)) == EA_OK) {
        ESP_LOGI(TAG, "Device code found in NVS: %s, entering paired mode", stored_device_code);
        is_paired = true;
    }

    while (1) {
        memset(&info, 0, sizeof(info));
        ea_err_t err = device_client_heartbeat(&info);

        if (err != EA_OK) {
            ESP_LOGW(TAG, "Heartbeat request failed: %d", err);
            if (err == EA_ERR_NET_SERVER) {
                display_sn_mismatch_info();
                s_device_register_task_started = false;
                vTaskDelete(NULL);
                return;
            }
            vTaskDelay(pdMS_TO_TICKS(DEVICE_EINK_REFRESH_INTERVAL_MS));
            continue;
        }

        if (info.registered) {
            if (!is_paired) {
                ESP_LOGI(TAG, "Device paired by user, deviceCode=%s", info.device_code);
                if (info.device_code[0] != '\0') {
                    (void)device_client_save_device_code(info.device_code);
                }
                is_paired = true;
                need_display_pair_success = true;
            }

            if (need_display_pair_success) {
                display_success_info();
                need_display_pair_success = false;
                ESP_LOGI(TAG, "Pair success displayed, entering task poll mode");
            }

            if (info.has_display_task) {
                ESP_LOGI(TAG, "Display task found: displayCode=%s", info.display_task.display_code);
#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
                ESP_LOGI(TAG, "device_reg stack watermark before task process: %u words",
                         (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
                device_client_process_display_task(&info.display_task);
#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
                ESP_LOGI(TAG, "device_reg stack watermark after task process: %u words",
                         (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
            } else {
                ESP_LOGI(TAG, "Heartbeat ok, no display task");
            }

            vTaskDelay(pdMS_TO_TICKS(DEVICE_EINK_REFRESH_INTERVAL_MS));
            continue;
        }

        /* 未注册状态 */
        is_paired = false;

        if (info.verify_code[0] == '\0') {
            ESP_LOGI(TAG, "Heartbeat returned empty verifyCode, requesting register");
            err = device_client_register(&info);
            if (err == EA_OK) {
                if (info.registered) {
                    ESP_LOGI(TAG, "Device paired during register fallback, deviceCode=%s", info.device_code);
                    if (info.device_code[0] != '\0') {
                        (void)device_client_save_device_code(info.device_code);
                    }
                    is_paired = true;
                    need_display_pair_success = true;
                    display_success_info();
                    vTaskDelay(pdMS_TO_TICKS(DEVICE_EINK_REFRESH_INTERVAL_MS));
                    continue;
                }
                display_verify_code_info(info.verify_code);
                snprintf(last_verify_code, sizeof(last_verify_code), "%s", info.verify_code);
                ESP_LOGI(TAG, "Verify code refreshed by register: %s", info.verify_code);
            } else {
                ESP_LOGW(TAG, "Register request failed: %d", err);
                if (err == EA_ERR_NET_SERVER) {
                    display_sn_mismatch_info();
                    s_device_register_task_started = false;
                    vTaskDelete(NULL);
                    return;
                }
            }
        } else if (strcmp(info.verify_code, last_verify_code) != 0) {
            display_verify_code_info(info.verify_code);
            snprintf(last_verify_code, sizeof(last_verify_code), "%s", info.verify_code);
            ESP_LOGI(TAG, "Verify code refreshed by heartbeat: %s", info.verify_code);
        } else {
            ESP_LOGI(TAG, "Heartbeat unregistered, verify code unchanged");
        }

        vTaskDelay(pdMS_TO_TICKS(DEVICE_EINK_REFRESH_INTERVAL_MS));
    }
}

/**
 * @brief 配网状态变化回调
 *
 * @param state 新配网状态
 * @param user_data 用户数据（prov_ctx_t*）
 *
 * 记录状态变化日志并处理关键状态：
 * - SUCCESS: WiFi已连接
 * - FAILED: 连接失败，等待重新配置
 * - CONFIG_RECEIVED: 收到新配置
 */
static void prov_state_cb(prov_state_t state, void *user_data)
{
    ESP_LOGI(TAG, "Provisioning state: %s", prov_state_to_string(state));

    if (state == PROV_STATE_SUCCESS) {
        ESP_LOGI(TAG, "WiFi connected successfully!");
        if (!s_device_register_task_started) {
            s_device_register_task_started = true;
            xTaskCreatePinnedToCore(
                device_register_task,
                "device_reg",
                16384,
                NULL,
                4,
                NULL,
                1
            );
        }
    } else if (state == PROV_STATE_FAILED) {
        ESP_LOGW(TAG, "WiFi connection failed, waiting for reconfiguration...");
        s_device_register_task_started = false;
        display_provisioning_info();
    } else if (state == PROV_STATE_CONFIG_RECEIVED) {
        ESP_LOGI(TAG, "WiFi config received, connecting...");
    } else if (state == PROV_STATE_WAITING) {
        s_device_register_task_started = false;
        display_provisioning_info();
    }
}

/**
 * @brief 初始化按钮GPIO
 *
 * 配置GPIO0/GPIO4为输入模式，启用内部上拉电阻。
 */
static void button_gpio_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << BUTTON_GPIO_NUM) | (1ULL << BUTTON_WHITE_GPIO_NUM),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
    ESP_LOGI(TAG, "Button GPIO initialized: GPIO%d (long press), GPIO%d (white refresh)",
             BUTTON_GPIO_NUM, BUTTON_WHITE_GPIO_NUM);
}

/**
 * @brief 按钮监控任务
 *
 * 轮询检测按钮状态，区分短按和长按事件。
 * 长按3秒触发重新配网。
 *
 * @param pvParameters 任务参数（未使用）
 *
 * TODO: 后续添加短按事件支持，用于强制拉取新图等操作
 */
static void button_task(void *pvParameters)
{
    (void)pvParameters;

    int64_t press_start_time = 0;
    bool is_pressed = false;
    bool white_is_pressed = false;

    ESP_LOGI(TAG, "Button task started");

    while (1) {
        bool current_level = gpio_get_level(BUTTON_GPIO_NUM) == 0;
        bool white_current_level = gpio_get_level(BUTTON_WHITE_GPIO_NUM) == 0;

        if (white_current_level && !white_is_pressed) {
            white_is_pressed = true;
            s_button_event = BUTTON_EVENT_WHITE_REFRESH;
            ESP_LOGI(TAG, "White refresh button pressed (GPIO%d)", BUTTON_WHITE_GPIO_NUM);
        } else if (!white_current_level && white_is_pressed) {
            white_is_pressed = false;
        }

        if (current_level && !is_pressed) {
            is_pressed = true;
            press_start_time = esp_timer_get_time() / 1000;
            s_button_event = BUTTON_EVENT_PRESSED;
            ESP_LOGI(TAG, "Button pressed");
        } else if (!current_level && is_pressed) {
            is_pressed = false;
            int64_t press_duration = (esp_timer_get_time() / 1000) - press_start_time;

            if (press_duration >= BUTTON_LONG_PRESS_TIME_MS) {
                s_button_event = BUTTON_EVENT_LONG_PRESS;
                ESP_LOGI(TAG, "Button long press detected: %lld ms", press_duration);
            } else if (press_duration >= BUTTON_SHORT_PRESS_TIME_MS) {
                s_button_event = BUTTON_EVENT_SHORT_PRESS;
                ESP_LOGI(TAG, "Button short press detected: %lld ms", press_duration);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_INTERVAL_MS));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== ESP32 Album Starting ===");
    ESP_LOGI(TAG, "ESP-IDF version: %s", esp_get_idf_version());

    ESP_ERROR_CHECK(nvs_flash_init());

    prov_ctx_t *prov = prov_init();
    if (prov == NULL) {
        ESP_LOGE(TAG, "Failed to init provisioning");
        return;
    }

    prov_set_state_callback(prov, prov_state_cb, prov);

    button_gpio_init();

    xTaskCreatePinnedToCore(
        button_task,
        "button",
        BUTTON_TASK_STACK_SIZE,
        NULL,
        BUTTON_TASK_PRIORITY,
        NULL,
        BUTTON_TASK_CORE
    );

    xTaskCreatePinnedToCore(
        album_app_task,
        "album_app",
        ALBUM_APP_TASK_STACK_SIZE,
        prov,
        ALBUM_APP_TASK_PRIORITY,
        NULL,
        ALBUM_APP_TASK_CORE
    );

    ESP_LOGI(TAG, "App main finished, tasks started");
}

/**
 * @brief 处理按钮事件
 *
 * @param prov 配网上下文
 *
 * 检查按钮事件标志并执行相应操作。
 */
static void handle_button_event(prov_ctx_t *prov)
{
    if (s_button_event == BUTTON_EVENT_LONG_PRESS) {
        s_button_event = BUTTON_EVENT_NONE;
        ESP_LOGI(TAG, "=== Button: Long press detected - starting provisioning ===");
        prov_clear_config();
        prov_start(prov);
    } else if (s_button_event == BUTTON_EVENT_WHITE_REFRESH) {
        s_button_event = BUTTON_EVENT_NONE;
        ESP_LOGI(TAG, "=== Button: GPIO4 pressed - force white refresh ===");
        display_force_white_refresh();
    }
    /* TODO: 后续添加短按处理 */
}

/**
 * @brief 相册业务主任务
 *
 * @param pvParameters 任务参数（prov_ctx_t*）
 *
 * 负责启动配网流程，等待WiFi连接成功后启动后续业务。
 * 业务逻辑包括：设备注册、图片拉取、显示任务、按钮处理。
 */
static void album_app_task(void *pvParameters)
{
    prov_ctx_t *prov = (prov_ctx_t *)pvParameters;

    ESP_LOGI(TAG, "Starting album application task");

    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "=== Starting provisioning ===");

    if (prov_start(prov) != EA_OK) {
        ESP_LOGE(TAG, "Failed to start provisioning");
        vTaskDelete(NULL);
        return;
    }

    prov_wifi_config_t wifi_cfg;

    if (prov_has_wifi_config(prov)) {
        ESP_LOGI(TAG, "WiFi config found, waiting for connection...");
    } else {
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "=== Connect to AP and configure WiFi ===");
        ESP_LOGI(TAG, "SSID: %s", CONFIG_EA_PROV_AP_SSID);
        ESP_LOGI(TAG, "Password: %s", CONFIG_EA_PROV_AP_PASSWORD);
        ESP_LOGI(TAG, "Web: http://192.168.4.1");
        ESP_LOGI(TAG, "");
    }

    while (1) {
        prov_state_t state = prov_get_state(prov);

        if (state == PROV_STATE_SUCCESS) {
            ESP_LOGI(TAG, "WiFi connected, starting album business...");
            break;
        } else if (state == PROV_STATE_FAILED) {
            ESP_LOGW(TAG, "Provisioning failed, waiting for reconfiguration...");
            prov_start(prov);
        }

        handle_button_event(prov);
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (prov_get_wifi_config(prov, &wifi_cfg) == EA_OK) {
        ESP_LOGI(TAG, "WiFi connected: %s", wifi_cfg.ssid);
    }

    ESP_LOGI(TAG, "Provisioning done!");

    ESP_LOGI(TAG, "=== Album business started ===");

    while (1) {
        handle_button_event(prov);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
