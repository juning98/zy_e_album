/**
 * @file app_resource.c
 * @brief 应用资源保护实现
 *
 * 本模块实现离线模式的资源保护机制，确保帧缓冲和多任务资源的安全访问。
 */

#include "app_resource.h"
#include "ea_err.h"
#include "ea_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"

#include <string.h>

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "APP_RESOURCE";

/** 默认帧缓冲大小（600x400 像素，每像素 1 字节） */
#define DEFAULT_FRAME_BUFFER_SIZE (600 * 400)

/* ==================== 静态变量 ==================== */

/** 模块是否已初始化 */
static bool s_initialized = false;

/** 当前运行模式 */
static app_mode_t s_current_mode = APP_MODE_ONLINE;

/** 帧缓冲上下文 */
static frame_buffer_ctx_t s_frame_buffer = {0};

/** 离线资源管理 */
static offline_resource_t s_offline_resource = {0};

/** 模式切换回调 */
static mode_switch_callback_t s_mode_switch_callback = NULL;
static void *s_mode_switch_user_data = NULL;
static app_mode_t s_pending_mode = APP_MODE_ONLINE;
static bool s_has_pending_switch = false;

/* ==================== 公开 API 实现 ==================== */

ea_err_t app_resource_init(size_t frame_buffer_size)
{
    if (s_initialized) {
        EA_LOGW(TAG, "Resource module already initialized");
        return EA_ERR_STATE;
    }

    // 使用默认大小
    if (frame_buffer_size == 0) {
        frame_buffer_size = DEFAULT_FRAME_BUFFER_SIZE;
    }

    // 分配帧缓冲
    s_frame_buffer.buffer = (uint8_t *)heap_caps_malloc(frame_buffer_size, MALLOC_CAP_SPIRAM);
    if (s_frame_buffer.buffer == NULL) {
        EA_LOGE(TAG, "Failed to allocate frame buffer from PSRAM (%zu bytes), trying default", frame_buffer_size);
        s_frame_buffer.buffer = (uint8_t *)malloc(frame_buffer_size);
    }
    if (s_frame_buffer.buffer == NULL) {
        EA_LOGE(TAG, "Failed to allocate frame buffer (%zu bytes)", frame_buffer_size);
        return EA_ERR_NO_MEM;
    }
    s_frame_buffer.size = frame_buffer_size;
    s_frame_buffer.in_use = false;
    s_frame_buffer.owner_task_id = 0;

    // 创建帧缓冲互斥锁
    s_frame_buffer.mutex = xSemaphoreCreateMutex();
    if (s_frame_buffer.mutex == NULL) {
        EA_LOGE(TAG, "Failed to create frame buffer mutex");
        free(s_frame_buffer.buffer);
        s_frame_buffer.buffer = NULL;
        return EA_ERR_NO_MEM;
    }

    // 创建状态锁
    s_offline_resource.state_lock = xSemaphoreCreateMutex();
    if (s_offline_resource.state_lock == NULL) {
        EA_LOGE(TAG, "Failed to create state lock");
        vSemaphoreDelete(s_frame_buffer.mutex);
        free(s_frame_buffer.buffer);
        s_frame_buffer.buffer = NULL;
        return EA_ERR_NO_MEM;
    }

    // 创建帧缓冲锁
    s_offline_resource.frame_lock = xSemaphoreCreateMutex();
    if (s_offline_resource.frame_lock == NULL) {
        EA_LOGE(TAG, "Failed to create frame lock");
        vSemaphoreDelete(s_offline_resource.state_lock);
        vSemaphoreDelete(s_frame_buffer.mutex);
        free(s_frame_buffer.buffer);
        s_frame_buffer.buffer = NULL;
        return EA_ERR_NO_MEM;
    }

    s_offline_resource.in_critical_section = false;
    s_offline_resource.critical_nest_count = 0;

    s_initialized = true;

    EA_LOGI(TAG, "Resource module initialized, frame buffer: %zu bytes", frame_buffer_size);
    return EA_OK;
}

ea_err_t app_resource_deinit(void)
{
    if (!s_initialized) {
        return EA_OK;
    }

    // 删除信号量
    if (s_offline_resource.frame_lock != NULL) {
        vSemaphoreDelete(s_offline_resource.frame_lock);
        s_offline_resource.frame_lock = NULL;
    }

    if (s_offline_resource.state_lock != NULL) {
        vSemaphoreDelete(s_offline_resource.state_lock);
        s_offline_resource.state_lock = NULL;
    }

    if (s_frame_buffer.mutex != NULL) {
        vSemaphoreDelete(s_frame_buffer.mutex);
        s_frame_buffer.mutex = NULL;
    }

    // 释放帧缓冲
    if (s_frame_buffer.buffer != NULL) {
        free(s_frame_buffer.buffer);
        s_frame_buffer.buffer = NULL;
    }

    s_initialized = false;

    EA_LOGI(TAG, "Resource module deinitialized");
    return EA_OK;
}

const frame_buffer_ctx_t *app_resource_get_frame_buffer_ctx(void)
{
    if (!s_initialized) {
        return NULL;
    }
    return &s_frame_buffer;
}

ea_err_t acquire_frame_buffer(uint32_t timeout_ms, uint8_t **out_buffer, size_t *out_size)
{
    if (!s_initialized) {
        EA_LOGE(TAG, "Resource module not initialized");
        return EA_ERR_NOT_INITIALIZED;
    }

    if (out_buffer == NULL || out_size == NULL) {
        return EA_ERR_INVALID;
    }

    // 转换超时时间
    TickType_t timeout_ticks = (timeout_ms == 0) ? 0 : pdMS_TO_TICKS(timeout_ms);

    // 尝试获取互斥锁
    if (xSemaphoreTake(s_frame_buffer.mutex, timeout_ticks) != pdTRUE) {
        EA_LOGW(TAG, "Failed to acquire frame buffer (timeout)");
        return EA_ERR_TIMEOUT;
    }

    // 检查是否已被占用
    if (s_frame_buffer.in_use) {
        xSemaphoreGive(s_frame_buffer.mutex);
        EA_LOGW(TAG, "Frame buffer already in use by task %lu",
                (unsigned long)s_frame_buffer.owner_task_id);
        return EA_ERR_STATE;
    }

    // 标记为使用中
    s_frame_buffer.in_use = true;
    s_frame_buffer.owner_task_id = (uint32_t)xTaskGetCurrentTaskHandle();

    // 释放互斥锁（只保护状态变更，不保护缓冲区访问）
    xSemaphoreGive(s_frame_buffer.mutex);

    // 返回缓冲区信息
    *out_buffer = s_frame_buffer.buffer;
    *out_size = s_frame_buffer.size;

    EA_LOGD(TAG, "Frame buffer acquired by task %lu", (unsigned long)s_frame_buffer.owner_task_id);
    return EA_OK;
}

ea_err_t release_frame_buffer(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    // 获取互斥锁
    if (xSemaphoreTake(s_frame_buffer.mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        EA_LOGE(TAG, "Failed to acquire mutex for release");
        return EA_ERR_STATE;
    }

    // 检查是否正在使用
    if (!s_frame_buffer.in_use) {
        xSemaphoreGive(s_frame_buffer.mutex);
        EA_LOGW(TAG, "Frame buffer not in use");
        return EA_ERR_STATE;
    }

    // 清除使用状态
    s_frame_buffer.in_use = false;
    s_frame_buffer.owner_task_id = 0;

    xSemaphoreGive(s_frame_buffer.mutex);

    EA_LOGD(TAG, "Frame buffer released");
    return EA_OK;
}

mode_switch_result_t request_mode_switch(app_mode_t new_mode,
                                          mode_switch_callback_t callback,
                                          void *user_data)
{
    if (!s_initialized) {
        return MODE_SWITCH_DENIED;
    }

    if (new_mode == s_current_mode) {
        // 已经是目标模式
        if (callback != NULL) {
            callback(new_mode, user_data);
        }
        return MODE_SWITCH_GRANTED;
    }

    // 检查帧缓冲是否正在使用
    if (s_frame_buffer.in_use) {
        // 资源被占用，等待安全切换点
        s_pending_mode = new_mode;
        s_mode_switch_callback = callback;
        s_mode_switch_user_data = user_data;
        s_has_pending_switch = true;

        EA_LOGI(TAG, "Mode switch pending: %s -> %s (frame buffer in use)",
                app_mode_to_str(s_current_mode), app_mode_to_str(new_mode));
        return MODE_SWITCH_PENDING;
    }

    // 可以立即切换
    app_mode_t old_mode = s_current_mode;
    s_current_mode = new_mode;

    EA_LOGI(TAG, "Mode switched: %s -> %s",
            app_mode_to_str(old_mode), app_mode_to_str(new_mode));

    if (callback != NULL) {
        callback(new_mode, user_data);
    }

    return MODE_SWITCH_GRANTED;
}

ea_err_t enter_critical_section(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    // 获取状态锁
    if (xSemaphoreTake(s_offline_resource.state_lock, portMAX_DELAY) != pdTRUE) {
        return EA_ERR_STATE;
    }

    s_offline_resource.critical_nest_count++;
    s_offline_resource.in_critical_section = true;

    return EA_OK;
}

ea_err_t exit_critical_section(void)
{
    if (!s_initialized) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (s_offline_resource.critical_nest_count == 0) {
        return EA_ERR_STATE;
    }

    s_offline_resource.critical_nest_count--;

    if (s_offline_resource.critical_nest_count == 0) {
        s_offline_resource.in_critical_section = false;
    }

    xSemaphoreGive(s_offline_resource.state_lock);

    return EA_OK;
}

bool is_in_critical_section(void)
{
    return s_initialized && s_offline_resource.in_critical_section;
}

app_mode_t app_resource_get_mode(void)
{
    return s_current_mode;
}

bool is_frame_buffer_in_use(void)
{
    return s_initialized && s_frame_buffer.in_use;
}

const offline_resource_t *app_resource_get_offline_resource(void)
{
    if (!s_initialized) {
        return NULL;
    }
    return &s_offline_resource;
}

const char *app_mode_to_str(app_mode_t mode)
{
    switch (mode) {
    case APP_MODE_ONLINE:  return "ONLINE";
    case APP_MODE_OFFLINE: return "OFFLINE";
    default:               return "UNKNOWN";
    }
}

/* ==================== 内部函数实现 ==================== */

/**
 * @brief 处理待处理的模式切换
 *
 * 在安全切换点调用，完成之前被延迟的模式切换。
 */
void process_pending_mode_switch(void)
{
    if (!s_has_pending_switch) {
        return;
    }

    // 检查帧缓冲是否仍被占用
    if (s_frame_buffer.in_use) {
        EA_LOGD(TAG, "Cannot process pending switch: frame buffer still in use");
        return;
    }

    // 执行切换
    app_mode_t old_mode = s_current_mode;
    s_current_mode = s_pending_mode;
    s_has_pending_switch = false;

    EA_LOGI(TAG, "Pending mode switch executed: %s -> %s",
            app_mode_to_str(old_mode), app_mode_to_str(s_current_mode));

    if (s_mode_switch_callback != NULL) {
        mode_switch_callback_t callback = s_mode_switch_callback;
        void *user_data = s_mode_switch_user_data;
        s_mode_switch_callback = NULL;
        s_mode_switch_user_data = NULL;
        callback(s_current_mode, user_data);
    }
}
