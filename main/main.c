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
#define BUTTON_LONG_PRESS_TIME_MS 3000  /**< 长按触发时间阈值（毫秒） */
#define BUTTON_SHORT_PRESS_TIME_MS 50   /**< 短按消抖时间（毫秒），防止抖动误触 */
#define BUTTON_POLL_INTERVAL_MS 50     /**< 按钮轮询间隔（毫秒） */

static void album_app_task(void *pvParameters);
static void button_task(void *pvParameters);

/**
 * @brief 按钮事件类型
 */
typedef enum {
    BUTTON_EVENT_NONE = 0,
    BUTTON_EVENT_PRESSED,        /**< 按钮按下 */
    BUTTON_EVENT_SHORT_PRESS,    /**< 短按释放（按下后短于长按阈值） */
    BUTTON_EVENT_LONG_PRESS,     /**< 长按释放（按下后达到长按阈值） */
} button_event_t;

/**
 * @brief 全局按钮事件标志
 */
static volatile button_event_t s_button_event = BUTTON_EVENT_NONE;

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

    display_draw_text(160, 56, "Welcome to", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text(164, 80, "ZyE Album", DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(40, 120, 360, DISPLAY_COLOR_BLACK);

    display_draw_text(72, 152, "Connect to AP and open", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text(108, 172, "http://192.168.4.1", DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(40, 214, 360, DISPLAY_COLOR_BLACK);

    display_draw_text(56, 248, "WiFi:", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text(112, 248, CONFIG_EA_PROV_AP_SSID, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_text(56, 276, "Password:", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text(144, 276, CONFIG_EA_PROV_AP_PASSWORD, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(40, 324, 360, DISPLAY_COLOR_BLACK);
    display_draw_text(80, 350, "Long press BOOT 3s", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text(120, 370, "to reconfigure", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);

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

    display_draw_text(160, 80, "Welcome to", DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_text(164, 104, "ZyE Album", DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);

    display_draw_hline(40, 160, 360, DISPLAY_COLOR_GREEN);
    display_draw_text(108, 192, "WiFi Connected!", DISPLAY_COLOR_GREEN, DISPLAY_COLOR_WHITE);

    err = display_update(true, 30000);
    if (err != EA_OK) {
        ESP_LOGE(TAG, "display_update failed: %d", err);
        return;
    }
    ESP_LOGI(TAG, "Success info displayed");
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
        display_success_info();
    } else if (state == PROV_STATE_FAILED) {
        ESP_LOGW(TAG, "WiFi connection failed, waiting for reconfiguration...");
        display_provisioning_info();
    } else if (state == PROV_STATE_CONFIG_RECEIVED) {
        ESP_LOGI(TAG, "WiFi config received, connecting...");
    } else if (state == PROV_STATE_WAITING) {
        display_provisioning_info();
    }
}

/**
 * @brief 初始化按钮GPIO
 *
 * 配置GPIO0为输入模式，启用内部上拉电阻。
 */
static void button_gpio_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << BUTTON_GPIO_NUM),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
    ESP_LOGI(TAG, "Button GPIO initialized: GPIO%d", BUTTON_GPIO_NUM);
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

    ESP_LOGI(TAG, "Button task started");

    while (1) {
        bool current_level = gpio_get_level(BUTTON_GPIO_NUM) == 0;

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
