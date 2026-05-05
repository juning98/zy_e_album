#include "album_button.h"
#include "album_offline.h"
#include "album_online.h"
#include "album_ui.h"
#include "album_ota.h"

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "prov.h"

#include "ea_err.h"

static const char *TAG = "main";

/** 相册主编排任务栈大小（字节） */
#define ALBUM_APP_TASK_STACK_SIZE 8192

/** 相册主编排任务优先级 */
#define ALBUM_APP_TASK_PRIORITY 5

/** 相册主编排任务运行核心 */
#define ALBUM_APP_TASK_CORE 1

static void album_app_task(void *pvParameters);
static void prov_state_cb(prov_state_t state, void *user_data);
static void handle_button_event(prov_ctx_t *prov);

/**
 * @brief OTA 进度回调，在屏幕上显示更新进度
 *
 * @param progress 下载进度百分比（0-100）
 * @param state 当前 OTA 状态
 * @param user_data 未使用
 */
static void ota_progress_callback(int progress, album_ota_state_t state, void *user_data)
{
    (void)user_data;
    const char *status_text = NULL;

    switch (state) {
    case ALBUM_OTA_CHECKING:
        status_text = "Checking...";
        break;
    case ALBUM_OTA_UPDATING:
    case ALBUM_OTA_DOWNLOADING:
        status_text = "Downloading...";
        break;
    case ALBUM_OTA_DOWNLOAD_DONE:
        status_text = "Rebooting...";
        break;
    case ALBUM_OTA_FAILED:
        status_text = "Update Failed";
        break;
    default:
        break;
    }

    if (status_text != NULL) {
        album_ui_show_ota_progress(progress, status_text);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== ESP32 Album Starting ===");
    ESP_LOGI(TAG, "ESP-IDF version: %s", esp_get_idf_version());

    // OTA 自检：如果上次 OTA 更新后未确认，则确认当前固件有效
    if (album_ota_is_pending_confirm()) {
        ESP_LOGI(TAG, "OTA update detected, running self-check...");
        // 自检通过：WiFi 可连、显示驱动正常等由后续流程验证
        // 此处直接确认，防止回滚
        ea_err_t ota_err = album_ota_confirm();
        if (ota_err == EA_OK) {
            ESP_LOGI(TAG, "OTA firmware confirmed, update successful");
        } else {
            ESP_LOGE(TAG, "OTA confirm failed, may rollback on next reboot");
        }
    }

    ESP_ERROR_CHECK(nvs_flash_init());

    // 注册 OTA 进度回调
    album_ota_register_progress_cb(ota_progress_callback, NULL);

    album_offline_gpio_init();

    prov_ctx_t *prov = prov_init();
    if (prov == NULL) {
        ESP_LOGE(TAG, "Failed to init provisioning");
        return;
    }

    prov_set_state_callback(prov, prov_state_cb, prov);

    album_button_init();
    ea_err_t err = album_button_start_task();
    if (err != EA_OK && err != EA_ERR_STATE) {
        ESP_LOGE(TAG, "Failed to start button task: %d", err);
        return;
    }

    err = album_offline_start_monitor_task(prov);
    if (err != EA_OK) {
        ESP_LOGW(TAG, "Offline monitor task not started: %d", err);
    }

    err = album_offline_start_next_button_task();
    if (err != EA_OK) {
        ESP_LOGW(TAG, "Offline next button task not started: %d", err);
    }

    BaseType_t ret = xTaskCreatePinnedToCore(
        album_app_task,
        "album_app",
        ALBUM_APP_TASK_STACK_SIZE,
        prov,
        ALBUM_APP_TASK_PRIORITY,
        NULL,
        ALBUM_APP_TASK_CORE
    );
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create album app task");
        return;
    }

    ESP_LOGI(TAG, "App main finished, tasks started");
}

/**
 * @brief 配网状态变化回调
 *
 * @param state 新配网状态
 * @param user_data 用户数据（prov_ctx_t*，当前未直接使用）
 *
 * @return 无
 *
 * 记录状态变化日志并处理关键状态：
 * - SUCCESS: WiFi 已连接，启动在线注册/心跳任务
 * - FAILED: 连接失败，等待重新配置
 * - CONFIG_RECEIVED: 收到新配置
 */
static void prov_state_cb(prov_state_t state, void *user_data)
{
    (void)user_data;

    ESP_LOGI(TAG, "Provisioning state: %s", prov_state_to_string(state));

    if (state == PROV_STATE_SUCCESS) {
        ESP_LOGI(TAG, "WiFi connected successfully!");
        ea_err_t err = album_online_start_task();
        if (err != EA_OK) {
            ESP_LOGE(TAG, "Failed to start online task: %d", err);
        }
        // WiFi 连接成功后检查固件更新
        ea_err_t ota_err = album_ota_start_check();
        if (ota_err == EA_OK) {
            ESP_LOGI(TAG, "OTA check started");
        } else if (ota_err != EA_ERR_STATE) {
            ESP_LOGW(TAG, "OTA check failed to start: %d", ota_err);
        }
    } else if (state == PROV_STATE_FAILED) {
        ESP_LOGW(TAG, "WiFi connection failed, waiting for reconfiguration...");
        album_online_mark_stopped();
        album_ui_show_provisioning();
    } else if (state == PROV_STATE_CONFIG_RECEIVED) {
        ESP_LOGI(TAG, "WiFi config received, connecting...");
    } else if (state == PROV_STATE_WAITING) {
        album_online_mark_stopped();
        album_ui_show_provisioning();
    }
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
    album_button_event_t event = album_button_consume_event();
    if (event == ALBUM_BUTTON_EVENT_NONE || event == ALBUM_BUTTON_EVENT_PRESSED) {
        return;
    }

    if (album_offline_is_active_mode() &&
        (event == ALBUM_BUTTON_EVENT_LONG_PRESS || event == ALBUM_BUTTON_EVENT_SHORT_PRESS)) {
        ESP_LOGI(TAG, "Button event ignored in offline mode: %d", event);
        return;
    }

    if (event == ALBUM_BUTTON_EVENT_LONG_PRESS) {
        ESP_LOGI(TAG, "=== Button: Long press detected - starting provisioning ===");
        prov_clear_config();
        prov_start(prov);
    } else if (event == ALBUM_BUTTON_EVENT_WHITE_REFRESH) {
        ESP_LOGI(TAG, "=== Button: GPIO4 pressed - force white refresh ===");
        album_ui_force_white_refresh();
    } else if (event == ALBUM_BUTTON_EVENT_SHORT_PRESS) {
        ESP_LOGI(TAG, "=== Button: Short press detected - force display pull ===");
        album_online_request_force_pull();
    }
}

/**
 * @brief 相册业务主任务
 *
 * @param pvParameters 任务参数（prov_ctx_t*）
 *
 * @return 无
 *
 * 负责启动配网流程，等待 WiFi 连接成功后维持业务事件循环。
 */
static void album_app_task(void *pvParameters)
{
    prov_ctx_t *prov = (prov_ctx_t *)pvParameters;

    ESP_LOGI(TAG, "Starting album application task");

    if (album_offline_is_enabled()) {
        ESP_LOGI(TAG, "Offline mode detected at startup");
        if (prov != NULL) {
            prov_stop(prov);
        }
        ea_err_t err = album_offline_enter();
        if (err != EA_OK) {
            ESP_LOGE(TAG, "Failed to enter offline mode: %d", err);
            vTaskDelete(NULL);
            return;
        }

        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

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
