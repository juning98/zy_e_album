#include "album_offline.h"

#include <stddef.h>

#include "esp_log.h"

#if defined(CONFIG_SD_STORAGE_ENABLED) && CONFIG_SD_STORAGE_ENABLED

#include "app_resource.h"
#include "driver/gpio.h"
#include "ea_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ofsm.h"
#include "ofsm_states.h"

static const char *TAG = "album_offline";

/** 离线模式开关 GPIO，高电平表示离线模式 */
#define OFFLINE_MODE_GPIO GPIO_NUM_41

/** 离线模式下一张按钮 GPIO，低电平触发 */
#define OFFLINE_NEXT_GPIO GPIO_NUM_42

/** 离线模式 GPIO 轮询间隔（毫秒） */
#define OFFLINE_GPIO_POLL_INTERVAL_MS 100

/** 离线模式任务句柄 */
static TaskHandle_t s_offline_mode_task_handle = NULL;

/** 离线下一张按钮任务句柄 */
static TaskHandle_t s_offline_next_task_handle = NULL;

/** 离线切换监控任务句柄 */
static TaskHandle_t s_offline_monitor_task_handle = NULL;

/** 离线任务运行标志 */
static bool s_offline_running = false;

static ea_err_t offline_start(void);
static void offline_stop(void);
static void offline_mode_switch_cb(app_mode_t new_mode, void *user_data);
static void offline_mode_monitor_task(void *pvParameters);
static void offline_next_button_task(void *pvParameters);
static void offline_mode_task(void *pvParameters);

void album_offline_gpio_init(void)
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

bool album_offline_is_enabled(void)
{
    return gpio_get_level(OFFLINE_MODE_GPIO) == 1;
}

bool album_offline_is_active_mode(void)
{
    return app_resource_get_mode() == APP_MODE_OFFLINE;
}

ea_err_t album_offline_enter(void)
{
    return offline_start();
}

ea_err_t album_offline_start_monitor_task(prov_ctx_t *prov)
{
    if (s_offline_monitor_task_handle != NULL) {
        return EA_OK;
    }

    BaseType_t ret = xTaskCreatePinnedToCore(
        offline_mode_monitor_task,
        "offline_mon",
        4096,
        prov,
        4,
        &s_offline_monitor_task_handle,
        1
    );

    if (ret != pdPASS) {
        s_offline_monitor_task_handle = NULL;
        ESP_LOGE(TAG, "Failed to create offline monitor task");
        return EA_ERR_NO_MEM;
    }

    return EA_OK;
}

ea_err_t album_offline_start_next_button_task(void)
{
    if (s_offline_next_task_handle != NULL) {
        return EA_OK;
    }

    BaseType_t ret = xTaskCreatePinnedToCore(
        offline_next_button_task,
        "offline_next",
        3072,
        NULL,
        4,
        &s_offline_next_task_handle,
        1
    );

    if (ret != pdPASS) {
        s_offline_next_task_handle = NULL;
        ESP_LOGE(TAG, "Failed to create offline next button task");
        return EA_ERR_NO_MEM;
    }

    return EA_OK;
}

/**
 * @brief 离线模式状态切换回调
 *
 * @param new_mode 新模式
 * @param user_data 用户数据（未使用）
 *
 * @return 无
 */
static void offline_mode_switch_cb(app_mode_t new_mode, void *user_data)
{
    (void)user_data;
    ESP_LOGI(TAG, "Offline mode switch completed: %s", app_mode_to_str(new_mode));
}

/**
 * @brief OFSM 状态转换回调，调用状态处理函数
 *
 * @param old_state 旧状态
 * @param new_state 新状态
 * @param event 触发事件
 * @param user_data 用户数据（未使用）
 *
 * @return 无
 */
static void ofsm_transition_cb(ofsm_state_t old_state,
                               ofsm_state_t new_state,
                               ofsm_event_t event,
                               void *user_data)
{
    (void)user_data;
    ofsm_state_handler(new_state, old_state, event);
}

/**
 * @brief 离线模式任务
 *
 * @param pvParameters 任务参数（未使用）
 *
 * @return 无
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

    /*
     * 资源模块初始化完成后再切换模式。
     * request_mode_switch() 依赖 app_resource_init() 创建的锁和状态。
     */
    (void)request_mode_switch(APP_MODE_OFFLINE, offline_mode_switch_cb, NULL);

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
 * @brief 启动离线模式任务
 *
 * @return 无
 */
static ea_err_t offline_start(void)
{
    if (s_offline_mode_task_handle != NULL) {
        return EA_OK;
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
        return EA_ERR_NO_MEM;
    }

    return EA_OK;
}

/**
 * @brief 停止离线模式任务
 *
 * @return 无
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
 *
 * @param pvParameters 配网上下文指针
 *
 * @return 无
 */
static void offline_mode_monitor_task(void *pvParameters)
{
    prov_ctx_t *prov = (prov_ctx_t *)pvParameters;
    bool last_offline = album_offline_is_enabled();

    ESP_LOGI(TAG, "Offline mode monitor started, initial=%s", last_offline ? "OFFLINE" : "ONLINE");

    if (last_offline) {
        if (prov != NULL) {
            prov_stop(prov);
        }
        offline_start();
    }

    while (1) {
        bool current_offline = album_offline_is_enabled();

        if (current_offline != last_offline) {
            ESP_LOGI(TAG, "Offline mode switch detected: %s", current_offline ? "OFFLINE" : "ONLINE");

            if (current_offline) {
                if (prov != NULL) {
                    prov_stop(prov);
                }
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
 *
 * @param pvParameters 任务参数（未使用）
 *
 * @return 无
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

#else

void album_offline_gpio_init(void)
{
}

bool album_offline_is_enabled(void)
{
    return false;
}

bool album_offline_is_active_mode(void)
{
    return false;
}

ea_err_t album_offline_enter(void)
{
    return EA_OK;
}

ea_err_t album_offline_start_monitor_task(prov_ctx_t *prov)
{
    (void)prov;
    return EA_OK;
}

ea_err_t album_offline_start_next_button_task(void)
{
    return EA_OK;
}

#endif
