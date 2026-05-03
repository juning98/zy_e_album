#include "album_button.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "album_button";

/** 按键扫描任务栈大小（字节） */
#define BUTTON_TASK_STACK_SIZE 4096

/** 按键扫描任务优先级 */
#define BUTTON_TASK_PRIORITY 4

/** 按键扫描任务运行核心 */
#define BUTTON_TASK_CORE 0

/** GPIO0 Boot 按钮 */
#define BUTTON_GPIO_NUM GPIO_NUM_0

/** GPIO4 白刷按钮 */
#define BUTTON_WHITE_GPIO_NUM GPIO_NUM_4

/** 长按触发时间阈值（毫秒） */
#define BUTTON_LONG_PRESS_TIME_MS 3000

/** 短按消抖时间（毫秒），防止抖动误触 */
#define BUTTON_SHORT_PRESS_TIME_MS 50

/** 按钮轮询间隔（毫秒） */
#define BUTTON_POLL_INTERVAL_MS 50

/** 全局按钮事件标志，由扫描任务写入、业务任务消费 */
static volatile album_button_event_t s_button_event = ALBUM_BUTTON_EVENT_NONE;

/** 按键扫描任务句柄，用于避免重复创建 */
static TaskHandle_t s_button_task_handle = NULL;

static void button_task(void *pvParameters);

void album_button_init(void)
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

ea_err_t album_button_start_task(void)
{
    if (s_button_task_handle != NULL) {
        return EA_ERR_STATE;
    }

    BaseType_t ret = xTaskCreatePinnedToCore(
        button_task,
        "button",
        BUTTON_TASK_STACK_SIZE,
        NULL,
        BUTTON_TASK_PRIORITY,
        &s_button_task_handle,
        BUTTON_TASK_CORE
    );

    if (ret != pdPASS) {
        s_button_task_handle = NULL;
        ESP_LOGE(TAG, "Failed to create button task");
        return EA_ERR_NO_MEM;
    }

    return EA_OK;
}

album_button_event_t album_button_consume_event(void)
{
    album_button_event_t event = s_button_event;
    s_button_event = ALBUM_BUTTON_EVENT_NONE;
    return event;
}

/**
 * @brief 按钮监控任务
 *
 * 轮询检测按钮状态，区分短按和长按事件。
 * 长按3秒触发重新配网，短按触发在线任务立即心跳拉取最新显示任务。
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
            s_button_event = ALBUM_BUTTON_EVENT_WHITE_REFRESH;
            ESP_LOGI(TAG, "White refresh button pressed (GPIO%d)", BUTTON_WHITE_GPIO_NUM);
        } else if (!white_current_level && white_is_pressed) {
            white_is_pressed = false;
        }

        if (current_level && !is_pressed) {
            is_pressed = true;
            press_start_time = esp_timer_get_time() / 1000;
            s_button_event = ALBUM_BUTTON_EVENT_PRESSED;
            ESP_LOGI(TAG, "Button pressed");
        } else if (!current_level && is_pressed) {
            is_pressed = false;
            int64_t press_duration = (esp_timer_get_time() / 1000) - press_start_time;

            if (press_duration >= BUTTON_LONG_PRESS_TIME_MS) {
                s_button_event = ALBUM_BUTTON_EVENT_LONG_PRESS;
                ESP_LOGI(TAG, "Button long press detected: %lld ms", press_duration);
            } else if (press_duration >= BUTTON_SHORT_PRESS_TIME_MS) {
                s_button_event = ALBUM_BUTTON_EVENT_SHORT_PRESS;
                ESP_LOGI(TAG, "Button short press detected: %lld ms", press_duration);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_INTERVAL_MS));
    }
}
