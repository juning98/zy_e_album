#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "ea_log.h"
#include "prov.h"

static const char *TAG = "main";

#define ALBUM_APP_TASK_STACK_SIZE 8192
#define ALBUM_APP_TASK_PRIORITY 5
#define ALBUM_APP_TASK_CORE 1

static void album_app_task(void *pvParameters);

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
    } else if (state == PROV_STATE_FAILED) {
        ESP_LOGW(TAG, "WiFi connection failed, waiting for reconfiguration...");
    } else if (state == PROV_STATE_CONFIG_RECEIVED) {
        ESP_LOGI(TAG, "WiFi config received, connecting...");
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

    xTaskCreatePinnedToCore(
        album_app_task,
        "album_app",
        ALBUM_APP_TASK_STACK_SIZE,
        prov,
        ALBUM_APP_TASK_PRIORITY,
        NULL,
        ALBUM_APP_TASK_CORE
    );

    ESP_LOGI(TAG, "App main finished, task started");
}

/**
 * @brief 相册业务主任务
 *
 * @param pvParameters 任务参数（prov_ctx_t*）
 *
 * 负责启动配网流程，等待WiFi连接成功后启动后续业务。
 * 业务逻辑包括：设备注册、图片拉取、显示任务、按钮处理。
 * 任务循环中定期喂狗避免看门狗超时。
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

        vTaskDelay(pdMS_TO_TICKS(100));
        esp_task_wdt_reset();
    }

    if (prov_get_wifi_config(prov, &wifi_cfg) == EA_OK) {
        ESP_LOGI(TAG, "WiFi connected: %s", wifi_cfg.ssid);
    }

    ESP_LOGI(TAG, "Provisioning done!");

    ESP_LOGI(TAG, "=== Album business started ===");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
