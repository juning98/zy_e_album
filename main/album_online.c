#include "album_online.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "album_display_task.h"
#include "album_ui.h"
#include "device_client.h"
#include "ea_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "album_online";

/** 在线任务心跳间隔（毫秒） */
#define DEVICE_EINK_REFRESH_INTERVAL_MS 20000

/** 在线任务栈大小（字节） */
#define DEVICE_REGISTER_TASK_STACK_SIZE 16384

/** 在线任务优先级 */
#define DEVICE_REGISTER_TASK_PRIORITY 4

/** 在线任务运行核心 */
#define DEVICE_REGISTER_TASK_CORE 1

/** 在线任务运行标志，避免重复创建 */
static bool s_device_register_task_started = false;

/** 在线任务句柄，用于短按按钮唤醒心跳等待 */
static TaskHandle_t s_device_register_task_handle = NULL;

/**
 * @brief 短按强制拉取请求标志
 *
 * true 表示在线心跳任务需要跳过本地已完成任务判断，立即向服务端拉取并刷新。
 */
static volatile bool s_force_display_pull_requested = false;

static void device_register_task(void *pvParameters);
static void wait_next_poll_or_force_pull(uint32_t timeout_ms);

ea_err_t album_online_start_task(void)
{
    if (s_device_register_task_started) {
        return EA_OK;
    }

    s_device_register_task_started = true;
    BaseType_t ret = xTaskCreatePinnedToCore(
        device_register_task,
        "device_reg",
        DEVICE_REGISTER_TASK_STACK_SIZE,
        NULL,
        DEVICE_REGISTER_TASK_PRIORITY,
        &s_device_register_task_handle,
        DEVICE_REGISTER_TASK_CORE
    );

    if (ret != pdPASS) {
        s_device_register_task_started = false;
        s_device_register_task_handle = NULL;
        ESP_LOGE(TAG, "Failed to create online task");
        return EA_ERR_NO_MEM;
    }

    return EA_OK;
}

void album_online_mark_stopped(void)
{
    s_device_register_task_started = false;
    s_device_register_task_handle = NULL;
}

void album_online_request_force_pull(void)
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
 * @brief 统一心跳任务
 *
 * @param pvParameters 任务参数（未使用）
 *
 * @return 无
 *
 * 流程：
 * 1) NVS已有deviceCode -> 静默进入心跳轮询（不刷Success页）
 * 2) 首次心跳判断注册状态
 * 3) 未注册 -> register获取验证码 -> 显示验证码页
 * 4) 每20秒心跳一次，检查状态/验证码/任务变化
 * 5) 已注册且有心跳任务 -> 下载并刷新墨水屏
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

    album_ui_show_temp_color_blocks_once();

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
                if (album_display_task_load_last_code(last_display_code, sizeof(last_display_code))) {
                    display_task_info_t startup_task = {0};
                    snprintf(startup_task.display_code, sizeof(startup_task.display_code), "%s", last_display_code);
                    ESP_LOGW(TAG, "Startup latest pull failed, fallback to last display code=%s", startup_task.display_code);
                    album_display_task_process(&startup_task);
                    startup_fallback_used = true;
                }
                startup_latest_checked = true;
            }

            if (err == EA_ERR_NET_SERVER) {
                album_ui_show_sn_mismatch();
                album_online_mark_stopped();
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
                album_ui_show_success();
                need_display_pair_success = false;
                ESP_LOGI(TAG, "Pair success displayed, entering task poll mode");
            }

            if (info.has_display_task) {
                char completed_display_code[32] = {0};
                if (album_display_task_load_last_code(completed_display_code, sizeof(completed_display_code)) &&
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
                album_display_task_process(&info.display_task);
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
                    album_ui_show_success();
                    wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
                    continue;
                }
                album_ui_show_verify_code(info.verify_code);
                snprintf(last_verify_code, sizeof(last_verify_code), "%s", info.verify_code);
                ESP_LOGI(TAG, "Verify code refreshed by register: %s", info.verify_code);
            } else {
                ESP_LOGW(TAG, "Register request failed: %d", err);
                if (err == EA_ERR_NET_SERVER) {
                    album_ui_show_sn_mismatch();
                    album_online_mark_stopped();
                    vTaskDelete(NULL);
                    return;
                }
            }
        } else if (strcmp(info.verify_code, last_verify_code) != 0) {
            album_ui_show_verify_code(info.verify_code);
            snprintf(last_verify_code, sizeof(last_verify_code), "%s", info.verify_code);
            ESP_LOGI(TAG, "Verify code refreshed by heartbeat: %s", info.verify_code);
        } else {
            ESP_LOGI(TAG, "Heartbeat unregistered, verify code unchanged");
        }

        wait_next_poll_or_force_pull(DEVICE_EINK_REFRESH_INTERVAL_MS);
    }
}
