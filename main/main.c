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
#include "nvs.h"
#include "nvs_flash.h"

#include "ea_log.h"
#include "prov.h"
#include "display.h"
#include "device_client.h"
#include "ea_crc32.h"
#include "esp_heap_caps.h"
#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
#include "ofsm.h"
#include "ofsm_states.h"
#include "app_resource.h"
#endif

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

#define DEVICE_EINK_REFRESH_INTERVAL_MS 20000
#define DISPLAY_ANTI_BURN_INTERVAL_MS (4ULL * 60ULL * 60ULL * 1000ULL)

// 临时颜色块屏幕显示 0: 关闭 1: 开启
#define ENABLE_TEMP_COLOR_BLOCKS_SCREEN 0

#define DISPLAY_TASK_MAX_RETRIES 3
#define ALBUM_NVS_NAMESPACE "album"
#define ALBUM_NVS_KEY_LAST_DISPLAY "last_disp_code"

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
#define OFFLINE_MODE_GPIO GPIO_NUM_41
#define OFFLINE_NEXT_GPIO GPIO_NUM_42
#define OFFLINE_GPIO_POLL_INTERVAL_MS 100
#define OFFLINE_MODE_SWITCH_TIMEOUT_MS 3000
#endif

static void album_app_task(void *pvParameters);
static void button_task(void *pvParameters);

static void device_register_task(void *pvParameters);

static void save_last_display_code(const char *display_code);
static bool load_last_display_code(char *out_display_code, size_t out_len);
static void request_force_display_pull(void);
static void wait_next_poll_or_force_pull(uint32_t timeout_ms);

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
static void offline_gpio_init(void);
static bool offline_mode_is_enabled(void);
static void offline_start(void);
static void offline_stop(void);
static void offline_mode_monitor_task(void *pvParameters);
static void offline_next_button_task(void *pvParameters);
#endif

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
static TaskHandle_t s_device_register_task_handle = NULL;
static int64_t s_last_whitening_ms = 0;

/**
 * @brief 短按强制拉取请求标志
 *
 * true 表示在线心跳任务需要跳过本地已完成任务判断，立即向服务端拉取并刷新。
 */
static volatile bool s_force_display_pull_requested = false;
#if (ENABLE_TEMP_COLOR_BLOCKS_SCREEN == 1)
static bool s_temp_color_blocks_shown = false;
#endif

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
static TaskHandle_t s_offline_mode_task_handle = NULL;
static TaskHandle_t s_offline_next_task_handle = NULL;
static TaskHandle_t s_offline_monitor_task_handle = NULL;
static bool s_offline_running = false;
#endif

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

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
/**
 * @brief 初始化离线模式 GPIO
 *
 * GPIO41: 模式切换开关（高=离线）
 * GPIO42: 下一张按钮（低电平触发）
 */
static void offline_gpio_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << OFFLINE_MODE_GPIO) | (1ULL << OFFLINE_NEXT_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);

    ESP_LOGI(TAG, "Offline GPIO initialized: GPIO%d (mode), GPIO%d (next)",
             OFFLINE_MODE_GPIO, OFFLINE_NEXT_GPIO);
}

/**
 * @brief 检测是否处于离线模式
 */
static bool offline_mode_is_enabled(void)
{
    return gpio_get_level(OFFLINE_MODE_GPIO) == 1;
}

/**
 * @brief 离线模式状态切换回调
 */
static void offline_mode_switch_cb(app_mode_t new_mode, void *user_data)
{
    (void)user_data;
    ESP_LOGI(TAG, "Offline mode switch completed: %s", app_mode_to_str(new_mode));
}

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
/**
 * @brief OFSM 状态转换回调，调用状态处理函数
 */
static void ofsm_transition_cb(ofsm_state_t old_state,
                                 ofsm_state_t new_state,
                                 ofsm_event_t event,
                                 void *user_data)
{
    (void)user_data;
    ofsm_state_handler(new_state, old_state, event);
}
#endif

/**
 * @brief 离线模式任务
 */
static void offline_mode_task(void *pvParameters)
{
    (void)pvParameters;

    ofsm_states_ctx_t states_ctx = {
        .play_interval_ms = DEFAULT_PLAY_INTERVAL_MS,
        .current_width = 0,
        .current_height = 0,
        .current_rotation = 0,
        .last_error = OFSM_ERROR_NONE,
        .sd_inserted = false,
    };

    ea_err_t err = ofsm_states_init(&states_ctx);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "ofsm_states_init failed: %d", err);
        s_offline_running = false;
        vTaskDelete(NULL);
        return;
    }

    err = app_resource_init((size_t)CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT);
    if (err != EA_OK && err != EA_ERR_STATE) {
        ESP_LOGE(TAG, "app_resource_init failed: %d", err);
        ofsm_states_deinit();
        s_offline_running = false;
        vTaskDelete(NULL);
        return;
    }

    err = ofsm_init(NULL, ofsm_transition_cb, NULL);
    if (err != EA_OK && err != EA_ERR_STATE) {
        ESP_LOGE(TAG, "ofsm_init failed: %d", err);
        ofsm_states_deinit();
        s_offline_running = false;
        vTaskDelete(NULL);
        return;
    }

    err = ofsm_start();
    if (err != EA_OK && err != EA_ERR_STATE) {
        ESP_LOGE(TAG, "ofsm_start failed: %d", err);
        ofsm_states_deinit();
        s_offline_running = false;
        vTaskDelete(NULL);
        return;
    }

    s_offline_running = true;
    ESP_LOGI(TAG, "Offline mode started");

    while (s_offline_running) {
        process_pending_mode_switch();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    ofsm_stop();
    ofsm_states_deinit();
    app_resource_deinit();

    ESP_LOGI(TAG, "Offline mode stopped");
    vTaskDelete(NULL);
}

/**
 * @brief 启动离线模式
 */
static void offline_start(void)
{
    if (s_offline_mode_task_handle != NULL) {
        return;
    }

    BaseType_t ret = xTaskCreatePinnedToCore(
        offline_mode_task,
        "offline",
        4096,
        NULL,
        5,
        &s_offline_mode_task_handle,
        1
    );

    if (ret != pdPASS) {
        s_offline_mode_task_handle = NULL;
        ESP_LOGE(TAG, "Failed to create offline mode task");
        return;
    }
}

/**
 * @brief 停止离线模式
 */
static void offline_stop(void)
{
    if (s_offline_mode_task_handle == NULL) {
        return;
    }

    s_offline_running = false;
    vTaskDelay(pdMS_TO_TICKS(100));
    s_offline_mode_task_handle = NULL;
}

/**
 * @brief 离线模式切换监控任务
 */
static void offline_mode_monitor_task(void *pvParameters)
{
    prov_ctx_t *prov = (prov_ctx_t *)pvParameters;
    bool last_offline = offline_mode_is_enabled();

    ESP_LOGI(TAG, "Offline mode monitor started, initial=%s", last_offline ? "OFFLINE" : "ONLINE");

    if (last_offline) {
        if (prov != NULL) {
            prov_stop(prov);
        }
        (void)request_mode_switch(APP_MODE_OFFLINE, offline_mode_switch_cb, NULL);
        offline_start();
    }

    while (1) {
        bool current_offline = offline_mode_is_enabled();

        if (current_offline != last_offline) {
            ESP_LOGI(TAG, "Offline mode switch detected: %s", current_offline ? "OFFLINE" : "ONLINE");

            if (current_offline) {
                if (prov != NULL) {
                    prov_stop(prov);
                }
                (void)request_mode_switch(APP_MODE_OFFLINE, offline_mode_switch_cb, NULL);
                offline_start();
            } else {
                (void)request_mode_switch(APP_MODE_ONLINE, offline_mode_switch_cb, NULL);
                offline_stop();
                if (prov != NULL) {
                    prov_start(prov);
                }
            }

            last_offline = current_offline;
        }

        vTaskDelay(pdMS_TO_TICKS(OFFLINE_GPIO_POLL_INTERVAL_MS));
    }
}

/**
 * @brief 离线模式下一张按钮任务
 */
static void offline_next_button_task(void *pvParameters)
{
    (void)pvParameters;
    bool last_level = true;

    ESP_LOGI(TAG, "Offline next button task started");

    while (1) {
        bool current_level = gpio_get_level(OFFLINE_NEXT_GPIO) == 0;

        if (current_level && !last_level) {
            (void)ofsm_send_event(OFSM_EVENT_BUTTON_NEXT, 0);
        }

        last_level = current_level;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
#endif

#if (ENABLE_TEMP_COLOR_BLOCKS_SCREEN == 1)
/**
 * @brief 临时显示全屏色块测试画面（用于相框定制）
 */
static void display_show_color_blocks_screen(void)
{
    if (display_init(NULL, NULL) != EA_OK) {
        ESP_LOGE(TAG, "Display init failed before color blocks screen");
        return;
    }

    uint8_t *frame_buf = display_get_framebuffer();
    if (frame_buf == NULL) {
        ESP_LOGE(TAG, "Frame buffer not available for color blocks screen");
        return;
    }

    const uint16_t panel_width = CONFIG_EA_DISPLAY_WIDTH;
    const uint16_t panel_height = CONFIG_EA_DISPLAY_HEIGHT;
    const int rows = 4;
    const int cols = 3;

    const display_color_t palette[] = {
        DISPLAY_COLOR_WHITE,
        DISPLAY_COLOR_BLACK,
        DISPLAY_COLOR_RED,
        DISPLAY_COLOR_YELLOW,
        DISPLAY_COLOR_BLUE,
        DISPLAY_COLOR_GREEN,
        DISPLAY_COLOR_WHITE,
        DISPLAY_COLOR_RED,
        DISPLAY_COLOR_YELLOW,
        DISPLAY_COLOR_BLUE,
        DISPLAY_COLOR_GREEN,
        DISPLAY_COLOR_BLACK,
    };

    for (uint16_t y = 0; y < panel_height; y++) {
        int row = (int)((uint32_t)y * (uint32_t)rows / (uint32_t)panel_height);
        if (row >= rows) {
            row = rows - 1;
        }
        for (uint16_t x = 0; x < panel_width; x++) {
            int col = (int)((uint32_t)x * (uint32_t)cols / (uint32_t)panel_width);
            if (col >= cols) {
                col = cols - 1;
            }
            int block_idx = row * cols + col;
            frame_buf[(size_t)y * panel_width + x] = (uint8_t)palette[block_idx];
        }
    }

    for (int c = 1; c < cols; c++) {
        uint16_t x = (uint16_t)((uint32_t)panel_width * (uint32_t)c / (uint32_t)cols);
        display_draw_vline(x, 0, panel_height - 1, DISPLAY_COLOR_BLACK);
    }
    for (int r = 1; r < rows; r++) {
        uint16_t y = (uint16_t)((uint32_t)panel_height * (uint32_t)r / (uint32_t)rows);
        display_draw_hline(0, y, panel_width - 1, DISPLAY_COLOR_BLACK);
    }

    ea_err_t err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Color blocks screen update failed: %d", err);
        return;
    }

    ESP_LOGI(TAG, "Color blocks screen displayed");
}
#endif

/**
 * @brief 保存最近一次成功显示的任务编码
 *
 * @param display_code 显示任务编码
 *
 * @return 无
 */
static void save_last_display_code(const char *display_code)
{
    if (display_code == NULL || display_code[0] == '\0') {
        return;
    }

    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(ALBUM_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Open album NVS failed: %s", esp_err_to_name(err));
        return;
    }

    err = nvs_set_str(nvs, ALBUM_NVS_KEY_LAST_DISPLAY, display_code);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Save last display code failed: %s", esp_err_to_name(err));
    }
}

/**
 * @brief 读取最近一次成功显示的任务编码
 *
 * @param out_display_code 输出缓存
 * @param out_len 输出缓存长度
 *
 * @return 是否读取到有效任务编码
 */
static bool load_last_display_code(char *out_display_code, size_t out_len)
{
    if (out_display_code == NULL || out_len == 0U) {
        return false;
    }

    out_display_code[0] = '\0';

    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(ALBUM_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        return false;
    }

    size_t len = out_len;
    err = nvs_get_str(nvs, ALBUM_NVS_KEY_LAST_DISPLAY, out_display_code, &len);
    nvs_close(nvs);

    return (err == ESP_OK && out_display_code[0] != '\0');
}

/**
 * @brief 请求在线任务立即拉取最新显示任务
 *
 * 短按按钮只设置请求标志并唤醒在线心跳任务，实际网络访问仍由
 * device_register_task 串行执行，避免按钮任务与心跳任务同时操作屏幕。
 *
 * @return 无
 */
static void request_force_display_pull(void)
{
    s_force_display_pull_requested = true;

    if (s_device_register_task_handle != NULL) {
        xTaskNotifyGive(s_device_register_task_handle);
    }
}

/**
 * @brief 等待下一次轮询，或被短按按钮提前唤醒
 *
 * @param timeout_ms 正常轮询等待时间（毫秒）
 *
 * @return 无
 *
 * @note 被通知唤醒后仅记录请求标志，由下一轮循环统一处理。
 */
static void wait_next_poll_or_force_pull(uint32_t timeout_ms)
{
    uint32_t notified = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(timeout_ms));
    if (notified > 0U) {
        s_force_display_pull_requested = true;
    }
}

/**
 * @brief 处理显示任务：下载分块数据并刷新屏幕
 *
 * @param task 显示任务信息
 *
 * @return 无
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

    display_task_info_t detail;
    ea_err_t err = device_client_fetch_display_info(task->display_code, &detail);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "Fetch display info failed: %d", err);
        return;
    }

    if (detail.display_code[0] == '\0') {
        snprintf(detail.display_code, sizeof(detail.display_code), "%s", task->display_code);
    }

    int image_width = (detail.width > 0) ? detail.width : task->width;
    int image_height = (detail.height > 0) ? detail.height : task->height;
    int total_size = (detail.total_size > 0) ? detail.total_size : task->total_size;

    if (image_width <= 0 || image_height <= 0 || total_size <= 0) {
        ESP_LOGE(TAG, "Invalid image metadata: width=%d height=%d total=%d",
                 image_width, image_height, total_size);
        return;
    }

    size_t image_pixel_count = (size_t)image_width * (size_t)image_height;
    if (image_pixel_count != (size_t)total_size || image_pixel_count > framebuffer_size) {
        ESP_LOGE(TAG, "Image metadata conflict: pixels=%u total=%d panel=%u",
                 (unsigned)image_pixel_count, total_size, (unsigned)framebuffer_size);
        return;
    }

    size_t block_capacity = sizeof(detail.blocks) / sizeof(detail.blocks[0]);
    if (detail.block_count <= 0 || detail.block_count > (int)block_capacity) {
        ESP_LOGE(TAG, "Invalid block_count=%d capacity=%u",
                 detail.block_count, (unsigned)block_capacity);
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

        if (detail.blocks[i].offset < 0 || detail.blocks[i].length <= 0) {
            ESP_LOGE(TAG, "Invalid block %d range: offset=%d len=%d",
                     i, detail.blocks[i].offset, detail.blocks[i].length);
            return;
        }

        size_t block_offset = (size_t)detail.blocks[i].offset;
        size_t expected_len = (size_t)detail.blocks[i].length;
        if (block_offset > (size_t)total_size || expected_len > ((size_t)total_size - block_offset)) {
            ESP_LOGE(TAG, "Block %d overflow: offset=%u len=%u total=%u",
                     i, (unsigned)block_offset, (unsigned)expected_len, (unsigned)total_size);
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

        memcpy(frame_buf + block_offset, block_buf, block_len);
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

    if (total_downloaded != (size_t)total_size) {
        ESP_LOGE(TAG, "Downloaded size mismatch: actual=%u expected=%u",
                 (unsigned)total_downloaded, (unsigned)total_size);
        return;
    }

    /* 服务端字节流转为设备端帧缓冲格式（按整帧像素转换） */
    convert_stream_to_framebuffer(frame_buf, frame_buf, (size_t)total_size);

    display_rotation_t rotation = DISPLAY_ROTATION_0;
    if (image_width > image_height) {
        rotation = DISPLAY_ROTATION_90;
        ESP_LOGI(TAG, "Landscape image (%dx%d), rotating 90 degrees",
                 image_width, image_height);
    } else {
        ESP_LOGI(TAG, "Portrait image (%dx%d), no rotation",
                 image_width, image_height);
    }

    display_frame_desc_t frame = {
        .data = frame_buf,
        .length = (size_t)total_size,
        .width = (uint16_t)image_width,
        .height = (uint16_t)image_height,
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
        save_last_display_code(detail.display_code);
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
    bool startup_latest_checked = false;
    bool startup_fallback_used = false;
    bool startup_force_redraw_pending = false;

    ESP_LOGI(TAG, "Device main task started");

#if (ENABLE_TEMP_COLOR_BLOCKS_SCREEN == 1)
    if (!s_temp_color_blocks_shown) {
        display_show_color_blocks_screen();
        s_temp_color_blocks_shown = true;
    }
#endif

#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
    ESP_LOGI(TAG, "device_reg stack watermark before loop: %u words",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif

    char stored_device_code[32] = {0};
    if (device_client_load_device_code(stored_device_code, sizeof(stored_device_code)) == EA_OK) {
        ESP_LOGI(TAG, "Device code found in NVS: %s, entering paired mode", stored_device_code);
        is_paired = true;
        startup_force_redraw_pending = true;
        ESP_LOGI(TAG, "Startup pull: will request latest task from heartbeat first");
    }

    while (1) {
        bool force_pull = s_force_display_pull_requested;
        if (force_pull) {
            s_force_display_pull_requested = false;
            (void)ulTaskNotifyTake(pdTRUE, 0);
            ESP_LOGI(TAG, "Force display pull requested by short press");
        }

        memset(&info, 0, sizeof(info));
        ea_err_t err = device_client_heartbeat(&info);

        if (err != EA_OK) {
            ESP_LOGW(TAG, "Heartbeat request failed: %d", err);

            if (is_paired && !startup_latest_checked && !startup_fallback_used) {
                char last_display_code[32] = {0};
                if (load_last_display_code(last_display_code, sizeof(last_display_code))) {
                    display_task_info_t startup_task = {0};
                    snprintf(startup_task.display_code, sizeof(startup_task.display_code), "%s", last_display_code);
                    ESP_LOGW(TAG, "Startup latest pull failed, fallback to last display code=%s", startup_task.display_code);
                    device_client_process_display_task(&startup_task);
                    startup_fallback_used = true;
                }
                startup_latest_checked = true;
            }

            if (err == EA_ERR_NET_SERVER) {
                display_sn_mismatch_info();
                s_device_register_task_started = false;
                vTaskDelete(NULL);
                return;
            }
            wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
            continue;
        }

        if (!startup_latest_checked) {
            startup_latest_checked = true;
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
                char completed_display_code[32] = {0};
                if (load_last_display_code(completed_display_code, sizeof(completed_display_code)) &&
                    strcmp(completed_display_code, info.display_task.display_code) == 0 &&
                    !startup_force_redraw_pending &&
                    !force_pull) {
                    ESP_LOGI(TAG, "Display task already completed locally, skip redraw: %s",
                             info.display_task.display_code);
                    wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
                    continue;
                }

                if (startup_force_redraw_pending) {
                    ESP_LOGI(TAG, "Startup first pull: force redraw from latest server task");
                } else if (force_pull) {
                    ESP_LOGI(TAG, "Short press pull: redraw current server task");
                }

                ESP_LOGI(TAG, "Display task found: displayCode=%s", info.display_task.display_code);
#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
                ESP_LOGI(TAG, "device_reg stack watermark before task process: %u words",
                         (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
                device_client_process_display_task(&info.display_task);
                startup_force_redraw_pending = false;
#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
                ESP_LOGI(TAG, "device_reg stack watermark after task process: %u words",
                         (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
            } else {
                if (force_pull) {
                    ESP_LOGI(TAG, "Short press pull completed, no display task");
                } else {
                    ESP_LOGI(TAG, "Heartbeat ok, no display task");
                }
                startup_force_redraw_pending = false;
            }

            wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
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
                    wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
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

        wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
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
                &s_device_register_task_handle,
                1
            );
        }
    } else if (state == PROV_STATE_FAILED) {
        ESP_LOGW(TAG, "WiFi connection failed, waiting for reconfiguration...");
        s_device_register_task_started = false;
        s_device_register_task_handle = NULL;
        display_provisioning_info();
    } else if (state == PROV_STATE_CONFIG_RECEIVED) {
        ESP_LOGI(TAG, "WiFi config received, connecting...");
    } else if (state == PROV_STATE_WAITING) {
        s_device_register_task_started = false;
        s_device_register_task_handle = NULL;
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
 * 短按触发在线任务立即心跳拉取最新显示任务。
 *
 * @param pvParameters 任务参数（未使用）
 *
 * @return 无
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

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
    offline_gpio_init();
#endif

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

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
    xTaskCreatePinnedToCore(
        offline_mode_monitor_task,
        "offline_mon",
        4096,
        prov,
        4,
        &s_offline_monitor_task_handle,
        1
    );

    xTaskCreatePinnedToCore(
        offline_next_button_task,
        "offline_next",
        3072,
        NULL,
        4,
        &s_offline_next_task_handle,
        1
    );
#endif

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
 * @return 无
 *
 * 检查按钮事件标志并执行相应操作。
 */
static void handle_button_event(prov_ctx_t *prov)
{
#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
    if (app_resource_get_mode() == APP_MODE_OFFLINE) {
        if (s_button_event == BUTTON_EVENT_LONG_PRESS || s_button_event == BUTTON_EVENT_SHORT_PRESS) {
            ESP_LOGI(TAG, "Button event ignored in offline mode: %d", s_button_event);
            s_button_event = BUTTON_EVENT_NONE;
            return;
        }
    }
#endif

    if (s_button_event == BUTTON_EVENT_LONG_PRESS) {
        s_button_event = BUTTON_EVENT_NONE;
        ESP_LOGI(TAG, "=== Button: Long press detected - starting provisioning ===");
        prov_clear_config();
        prov_start(prov);
    } else if (s_button_event == BUTTON_EVENT_WHITE_REFRESH) {
        s_button_event = BUTTON_EVENT_NONE;
        ESP_LOGI(TAG, "=== Button: GPIO4 pressed - force white refresh ===");
        display_force_white_refresh();
    } else if (s_button_event == BUTTON_EVENT_SHORT_PRESS) {
        s_button_event = BUTTON_EVENT_NONE;
        ESP_LOGI(TAG, "=== Button: Short press detected - force display pull ===");
        request_force_display_pull();
    }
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

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED
    if (offline_mode_is_enabled()) {
        ESP_LOGI(TAG, "Offline mode detected at startup");
        if (prov != NULL) {
            prov_stop(prov);
        }
        (void)request_mode_switch(APP_MODE_OFFLINE, offline_mode_switch_cb, NULL);
        offline_start();

        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
#endif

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
