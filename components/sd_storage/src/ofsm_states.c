/**
 * @file ofsm_states.c
 * @brief 离线状态机状态处理实现
 *
 * 本模块实现各个状态的具体处理逻辑，包括：
 *   - INIT 状态：SD 卡初始化
 *   - LOADING 状态：图片加载
 *   - DISPLAY 状态：显示刷新
 *   - ERROR 状态：错误恢复
 *   - IDLE 状态：定时器触发
 */

#include "ofsm.h"
#include "ofsm_states.h"
#include "sd_card.h"
#include "sd_playlist.h"
#include "sd_image_store.h"
#include "app_resource.h"
#include "display.h"
#include "ea_log.h"
#include "ea_err.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"

#include <string.h>

/* ==================== 常量定义 ==================== */

/** 模块日志标签 */
static const char *TAG = "OFSM_STATES";

/** IDLE 状态默认定时器间隔（毫秒） */
#define IDLE_TIMER_DEFAULT_INTERVAL_MS 60000

/** 最小定时器间隔（毫秒） */
#define MIN_TIMER_INTERVAL_MS 5000

/** 最大定时器间隔（毫秒） */
#define MAX_TIMER_INTERVAL_MS 3600000

/** 显示超时时间（毫秒） */
#define DISPLAY_TIMEOUT_MS 60000

/* ==================== 静态变量 ==================== */

/** 状态机上下文 */
static ofsm_states_ctx_t s_ctx = {0};

/** IDLE 状态定时器 */
static TimerHandle_t s_idle_timer = NULL;

/** 当前加载的图片路径 */
static char s_current_image_path[256] = {0};

/* ==================== 内部函数声明 ==================== */

/**
 * @brief IDLE 状态定时器回调
 *
 * @param xTimer 定时器句柄
 */
static void idle_timer_callback(TimerHandle_t xTimer);

/**
 * @brief 处理 INIT 状态
 *
 * @return 操作结果
 */
static ea_err_t handle_init_state(void);

/**
 * @brief 处理 LOADING 状态
 *
 * @return 操作结果
 */
static ea_err_t handle_loading_state(void);

/**
 * @brief 处理 DISPLAY 状态
 *
 * @return 操作结果
 */
static ea_err_t handle_display_state(void);

/**
 * @brief 处理 ERROR 状态
 *
 * @return 操作结果
 */
static ea_err_t handle_error_state(void);

/**
 * @brief 处理 IDLE 状态
 *
 * @return 操作结果
 */
static ea_err_t handle_idle_state(void);

/**
 * @brief 显示错误提示界面
 *
 * @param error_type 错误类型
 */
static void display_error_screen(ofsm_error_type_t error_type);

/**
 * @brief 启动 IDLE 定时器
 */
static void start_idle_timer(void);

/**
 * @brief 停止 IDLE 定时器
 */
static void stop_idle_timer(void);

/* ==================== 公开 API 实现 ==================== */

ea_err_t ofsm_states_init(const ofsm_states_ctx_t *ctx)
{
    if (ctx == NULL) {
        EA_LOGE(TAG, "Invalid context parameter");
        return EA_ERR_INVALID;
    }

    // 保存上下文
    s_ctx = *ctx;

    // 初始化 SD 卡模块
    sd_card_config_t sd_config;
    sd_card_get_default_config(&sd_config);

    ea_err_t err = sd_card_init(&sd_config);
    if (err != EA_OK && err != EA_ERR_STATE) {
        EA_LOGE(TAG, "Failed to init SD card module: %d", err);
        return err;
    }

    // 初始化播放列表
    err = sd_playlist_init(PLAYLIST_MAX_ITEMS);
    if (err != EA_OK && err != EA_ERR_STATE) {
        EA_LOGE(TAG, "Failed to init playlist: %d", err);
        return err;
    }

    // 创建 IDLE 定时器
    if (s_idle_timer == NULL) {
        s_idle_timer = xTimerCreate("ofsm_idle_timer",
                                     pdMS_TO_TICKS(IDLE_TIMER_DEFAULT_INTERVAL_MS),
                                     pdFALSE,  // 单次触发
                                     NULL,
                                     idle_timer_callback);
        if (s_idle_timer == NULL) {
            EA_LOGE(TAG, "Failed to create idle timer");
            return EA_ERR_NO_MEM;
        }
    }

    EA_LOGI(TAG, "State handlers initialized");
    return EA_OK;
}

ea_err_t ofsm_states_deinit(void)
{
    // 停止并删除定时器
    stop_idle_timer();
    if (s_idle_timer != NULL) {
        xTimerDelete(s_idle_timer, 0);
        s_idle_timer = NULL;
    }

    // 反初始化播放列表
    sd_playlist_deinit();

    // 反初始化 SD 卡模块
    sd_card_deinit();

    // 清空上下文
    memset(&s_ctx, 0, sizeof(s_ctx));

    EA_LOGI(TAG, "State handlers deinitialized");
    return EA_OK;
}

ea_err_t ofsm_state_handler(ofsm_state_t state, ofsm_state_t prev_state, ofsm_event_t event)
{
    ea_err_t err = EA_OK;

    EA_LOGI(TAG, "State handler: %s -> %s (event: %s)",
            ofsm_state_to_str(prev_state),
            ofsm_state_to_str(state),
            ofsm_event_to_str(event));

    switch (state) {
    case OFSM_STATE_INIT:
        err = handle_init_state();
        break;

    case OFSM_STATE_INIT_FAILED:
        // 初始化失败，显示错误提示
        display_error_screen(OFSM_ERROR_SD_INIT);
        break;

    case OFSM_STATE_IDLE:
        err = handle_idle_state();
        break;

    case OFSM_STATE_LOADING:
        err = handle_loading_state();
        break;

    case OFSM_STATE_DISPLAY:
        err = handle_display_state();
        break;

    case OFSM_STATE_ERROR:
        err = handle_error_state();
        break;

    case OFSM_STATE_SHUTDOWN:
        // 关闭状态，停止定时器并清理资源
        stop_idle_timer();
        EA_LOGI(TAG, "Shutdown state entered, resources cleaned");
        break;

    default:
        EA_LOGW(TAG, "Unhandled state: %s", ofsm_state_to_str(state));
        break;
    }

    return err;
}

ofsm_error_type_t ofsm_states_get_last_error(void)
{
    return s_ctx.last_error;
}

void ofsm_states_set_play_interval(uint32_t interval_ms)
{
    // 限制范围
    if (interval_ms < MIN_TIMER_INTERVAL_MS) {
        interval_ms = MIN_TIMER_INTERVAL_MS;
    } else if (interval_ms > MAX_TIMER_INTERVAL_MS) {
        interval_ms = MAX_TIMER_INTERVAL_MS;
    }

    s_ctx.play_interval_ms = interval_ms;
    EA_LOGI(TAG, "Play interval set to %lu ms", (unsigned long)interval_ms);
}

/* ==================== 内部函数实现 ==================== */

static void idle_timer_callback(TimerHandle_t xTimer)
{
    (void)xTimer;

    // 定时器触发，发送 TIMER 事件到状态机
    EA_LOGI(TAG, "Idle timer fired, triggering next image load");
    ofsm_send_event(OFSM_EVENT_TIMER, 0);
}

static ea_err_t handle_init_state(void)
{
    EA_LOGI(TAG, "Handling INIT state: initializing SD card");

    // 从 INIT_FAILED 重入时，重置 SD 卡模块以允许重新初始化
    sd_poll_state_t current_poll_state = sd_card_get_poll_state();
    if (current_poll_state == SD_POLL_STATE_FAILED) {
        EA_LOGI(TAG, "SD card was in FAILED state, resetting for retry");
        ea_err_t err = sd_card_reset();
        if (err != EA_OK) {
            EA_LOGE(TAG, "Failed to reset SD card module: %d", err);
            s_ctx.last_error = OFSM_ERROR_SD_INIT;
            return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
        }
    }

    // 轮询 SD 卡初始化
    sd_poll_state_t poll_state = sd_card_init_poll();

    switch (poll_state) {
    case SD_POLL_STATE_DONE:
        // SD 卡初始化成功，加载播放列表
        EA_LOGI(TAG, "SD card initialized, loading playlist");
        {
            ea_err_t err = sd_playlist_load();
            if (err != EA_OK) {
                EA_LOGE(TAG, "Failed to load playlist: %d", err);
                s_ctx.last_error = OFSM_ERROR_NO_PLAYLIST;
                return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
            }

            // 检查播放列表是否为空
            if (sd_playlist_get_count() == 0) {
                EA_LOGW(TAG, "Playlist is empty");
                s_ctx.last_error = OFSM_ERROR_NO_IMAGES;
                return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
            }
        }

        // 发送加载完成事件
        EA_LOGI(TAG, "Init complete, %d images found", sd_playlist_get_count());
        return ofsm_send_event(OFSM_EVENT_LOAD_COMPLETE, 0);

    case SD_POLL_STATE_FAILED:
        // SD 卡初始化失败
        EA_LOGE(TAG, "SD card initialization failed");
        s_ctx.last_error = OFSM_ERROR_SD_INIT;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);

    default:
        // 初始化进行中，等待下次轮询
        EA_LOGD(TAG, "SD card init in progress: %s", sd_poll_state_to_str(poll_state));
        // 重新发送 TIMER 事件以继续轮询
        vTaskDelay(pdMS_TO_TICKS(100));
        return ofsm_send_event(OFSM_EVENT_TIMER, 0);
    }
}

static ea_err_t handle_loading_state(void)
{
    EA_LOGI(TAG, "Handling LOADING state: loading next image");

    // 检查播放列表有效性
    if (!sd_playlist_is_valid()) {
        EA_LOGE(TAG, "Playlist is not valid");
        s_ctx.last_error = OFSM_ERROR_NO_PLAYLIST;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 获取当前播放项
    playlist_item_t item;
    ea_err_t err = sd_playlist_get_current(&item);
    if (err != EA_OK) {
        EA_LOGE(TAG, "Failed to get current playlist item: %d", err);
        s_ctx.last_error = OFSM_ERROR_NO_IMAGES;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 检查文件是否存在
    FILE *f = fopen(item.full_path, "r");
    if (f == NULL) {
        EA_LOGE(TAG, "Image file not found: %s", item.full_path);
        s_ctx.last_error = OFSM_ERROR_FILE_NOT_FOUND;
        // 跳到下一项
        sd_playlist_move_next();
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }
    fclose(f);

    // 保存当前图片路径
    strncpy(s_current_image_path, item.full_path, sizeof(s_current_image_path) - 1);
    s_current_image_path[sizeof(s_current_image_path) - 1] = '\0';

    // 获取帧缓冲
    uint8_t *frame_buf = NULL;
    size_t frame_size = 0;
    err = acquire_frame_buffer(5000, &frame_buf, &frame_size);
    if (err != EA_OK || frame_buf == NULL) {
        EA_LOGE(TAG, "Failed to acquire frame buffer: %d", err);
        s_ctx.last_error = OFSM_ERROR_DISPLAY;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 加载图片到帧缓冲
    image_header_t header;
    size_t bytes_read = 0;
    err = sd_image_load_full(item.full_path, &header, frame_buf, frame_size, &bytes_read);
    if (err != EA_OK) {
        EA_LOGE(TAG, "Failed to load image: %d", err);
        release_frame_buffer();
        s_ctx.last_error = OFSM_ERROR_FILE_READ;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 将服务端像素编码转换为设备端显示编码
    // 服务端: BLACK=0x00, WHITE=0xFF, YELLOW=0xFC, RED=0xE0, BLUE=0x03, GREEN=0x1C
    // 设备端: BLACK=0x00, WHITE=0x11, YELLOW=0x22, RED=0x33, BLUE=0x55, GREEN=0x66
    for (size_t i = 0; i < bytes_read; i++) {
        uint8_t pixel = frame_buf[i];
        switch (pixel) {
        case 0xFF: frame_buf[i] = 0x11; break;
        case 0xFC: frame_buf[i] = 0x22; break;
        case 0xE0: frame_buf[i] = 0x33; break;
        case 0x03: frame_buf[i] = 0x55; break;
        case 0x1C: frame_buf[i] = 0x66; break;
        default: break;
        }
    }

    // 释放帧缓冲
    release_frame_buffer();

    // 保存图片元数据
    s_ctx.current_width = header.width;
    s_ctx.current_height = header.height;
    // 旋转角度编码转换：ELBP文件头使用 0-3 编码（0=0°, 1=90°, 2=180°, 3=270°）
    switch (header.rotation) {
    case 1:  s_ctx.current_rotation = 90; break;
    case 2:  s_ctx.current_rotation = 180; break;
    case 3:  s_ctx.current_rotation = 270; break;
    default: s_ctx.current_rotation = 0; break;
    }

    EA_LOGI(TAG, "Image loaded: %s (%dx%d, rotation=%d)",
            item.full_path, header.width, header.height, header.rotation);

    // 发送加载完成事件
    return ofsm_send_event(OFSM_EVENT_LOAD_COMPLETE, 0);
}

static ea_err_t handle_display_state(void)
{
    EA_LOGI(TAG, "Handling DISPLAY state: refreshing screen");

    // 获取帧缓冲
    uint8_t *frame_buf = NULL;
    size_t frame_size = 0;
    ea_err_t err = acquire_frame_buffer(5000, &frame_buf, &frame_size);
    if (err != EA_OK || frame_buf == NULL) {
        EA_LOGE(TAG, "Failed to acquire frame buffer for display: %d", err);
        s_ctx.last_error = OFSM_ERROR_DISPLAY;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 初始化显示模块
    err = display_init(NULL, NULL);
    if (err != EA_OK) {
        EA_LOGE(TAG, "Failed to init display: %d", err);
        release_frame_buffer();
        s_ctx.last_error = OFSM_ERROR_DISPLAY;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 确定旋转角度
    display_rotation_t rotation = DISPLAY_ROTATION_0;
    if (s_ctx.current_rotation == 90) {
        rotation = DISPLAY_ROTATION_90;
    } else if (s_ctx.current_rotation == 180) {
        rotation = DISPLAY_ROTATION_180;
    } else if (s_ctx.current_rotation == 270) {
        rotation = DISPLAY_ROTATION_270;
    }

    // 如果图片宽大于高且未指定旋转，自动旋转 90 度
    if (rotation == DISPLAY_ROTATION_0 && s_ctx.current_width > s_ctx.current_height) {
        rotation = DISPLAY_ROTATION_90;
        EA_LOGI(TAG, "Auto-rotating landscape image to portrait");
    }

    // 创建帧描述符
    display_frame_desc_t frame = {
        .data = frame_buf,
        .length = frame_size,
        .width = s_ctx.current_width,
        .height = s_ctx.current_height,
        .full_refresh = true,
        .rotation = rotation,
    };

    // 同步刷新屏幕
    err = display_refresh_sync(&frame, DISPLAY_TIMEOUT_MS);
    if (err != EA_OK) {
        EA_LOGE(TAG, "Display refresh failed: %d", err);
        release_frame_buffer();
        s_ctx.last_error = OFSM_ERROR_DISPLAY;
        return ofsm_send_event(OFSM_EVENT_LOAD_FAILED, 0);
    }

    // 释放帧缓冲
    release_frame_buffer();

    // 移动到下一项
    sd_playlist_move_next();

    // 保存进度
    sd_playlist_save_progress();

    EA_LOGI(TAG, "Display refresh completed");

    // 发送显示完成事件
    return ofsm_send_event(OFSM_EVENT_DISPLAY_DONE, 0);
}

static ea_err_t handle_error_state(void)
{
    EA_LOGI(TAG, "Handling ERROR state: last_error=%d", s_ctx.last_error);

    // 根据错误类型显示提示界面
    display_error_screen(s_ctx.last_error);

    // 错误状态下等待恢复，不做额外操作
    // 可以通过以下事件恢复：
    //   - BUTTON_NEXT: 重新尝试加载
    //   - SD_INSERTED: SD 卡重新插入
    //   - RECOVER: 显式恢复

    return EA_OK;
}

static ea_err_t handle_idle_state(void)
{
    EA_LOGI(TAG, "Handling IDLE state: waiting for next trigger");

    // 启动 IDLE 定时器，定时到期后触发下一张加载
    start_idle_timer();

    return EA_OK;
}

static void display_error_screen(ofsm_error_type_t error_type)
{
    // 初始化显示模块
    if (display_init(NULL, NULL) != EA_OK) {
        EA_LOGE(TAG, "Failed to init display for error screen");
        return;
    }

    // 清屏为白色
    display_fill_screen(DISPLAY_COLOR_WHITE, true);

    // 绘制标题
    display_draw_text_5x7(74, 44, "OFFLINE MODE", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
    display_draw_hline(24, 88, 376, DISPLAY_COLOR_BLACK);

    // 根据错误类型显示不同提示
    switch (error_type) {
    case OFSM_ERROR_NONE:
        // 无错误，不显示
        break;

    case OFSM_ERROR_SD_INIT:
        display_draw_text_5x7(44, 140, "TF CARD ERROR", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(32, 200, "CHECK TF CARD", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 260, "AND RESTART", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        break;

    case OFSM_ERROR_NO_SD:
        display_draw_text_5x7(68, 140, "NO TF CARD", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 200, "INSERT TF CARD", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 260, "AND RESTART", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        break;

    case OFSM_ERROR_NO_PLAYLIST:
    case OFSM_ERROR_NO_IMAGES:
        display_draw_text_5x7(68, 140, "NO IMAGES", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 200, "COPY IMAGES TO", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 260, "/SDCARD/IMAGES", 2, DISPLAY_COLOR_BLUE, DISPLAY_COLOR_WHITE);
        break;

    case OFSM_ERROR_FILE_NOT_FOUND:
        display_draw_text_5x7(44, 140, "FILE MISSING", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 200, "IMAGE FILE", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 260, "NOT FOUND", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        break;

    case OFSM_ERROR_FILE_READ:
        display_draw_text_5x7(44, 140, "READ ERROR", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 200, "FAILED TO READ", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 260, "IMAGE FILE", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        break;

    case OFSM_ERROR_DISPLAY:
        display_draw_text_5x7(44, 140, "DISPLAY ERROR", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 200, "SCREEN REFRESH", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        display_draw_text_5x7(24, 260, "FAILED", 2, DISPLAY_COLOR_BLACK, DISPLAY_COLOR_WHITE);
        break;

    default:
        display_draw_text_5x7(44, 140, "UNKNOWN ERROR", 2, DISPLAY_COLOR_RED, DISPLAY_COLOR_WHITE);
        break;
    }

    // 刷新屏幕
    display_update(true, 30000);
}

static void start_idle_timer(void)
{
    if (s_idle_timer == NULL) {
        return;
    }

    // 获取播放间隔
    uint32_t interval = s_ctx.play_interval_ms;
    if (interval == 0) {
        // 从播放列表配置获取
        playlist_config_t config;
        if (sd_playlist_get_config(&config) == EA_OK && config.play_interval_ms > 0) {
            interval = config.play_interval_ms;
        } else {
            interval = IDLE_TIMER_DEFAULT_INTERVAL_MS;
        }
    }

    // 停止现有定时器
    xTimerStop(s_idle_timer, 0);

    // 设置新的间隔并启动
    xTimerChangePeriod(s_idle_timer, pdMS_TO_TICKS(interval), 0);
    xTimerStart(s_idle_timer, 0);

    EA_LOGI(TAG, "Idle timer started: %lu ms", (unsigned long)interval);
}

static void stop_idle_timer(void)
{
    if (s_idle_timer != NULL) {
        xTimerStop(s_idle_timer, 0);
        EA_LOGD(TAG, "Idle timer stopped");
    }
}
