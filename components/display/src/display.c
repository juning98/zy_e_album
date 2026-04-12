/**
 * @file display.c
 * @brief 显示子系统核心实现
 *
 * 本模块负责：
 *   - 显示驱动的统一封装和初始化
 *   - 刷新请求的异步队列处理
 *   - 性能指标采集和统计
 *   - 帧缓冲管理
 *
 * 设计要点：
 *   - display_task 独立任务处理刷新，确保主控流程不被阻塞
 *   - 指标更新在单一上下文执行，无需额外同步
 */

#include "display.h"
#include "epd_gdep040e01.h"
#include "font_8x16.h"

#include <inttypes.h>
#include <string.h>

#include "ea_log.h"
#include "ea_time.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define DISPLAY_TAG "display"

/**
 * @brief 默认配置值
 */
#ifndef CONFIG_EA_DISPLAY_WIDTH
#define CONFIG_EA_DISPLAY_WIDTH 400
#endif

#ifndef CONFIG_EA_DISPLAY_HEIGHT
#define CONFIG_EA_DISPLAY_HEIGHT 600
#endif

#ifndef CONFIG_EA_DISPLAY_QUEUE_DEPTH
#define CONFIG_EA_DISPLAY_QUEUE_DEPTH 4
#endif

#ifndef CONFIG_EA_DISPLAY_TASK_STACK
#define CONFIG_EA_DISPLAY_TASK_STACK 6144
#endif

#ifndef CONFIG_EA_DISPLAY_REFRESH_RETRY_MAX
#define CONFIG_EA_DISPLAY_REFRESH_RETRY_MAX 3
#endif

/**
 * @brief 刷新请求类型
 */
typedef enum {
    DISPLAY_REQ_FRAME = 0,  /**< 全屏刷新请求 */
    DISPLAY_REQ_REGION      /**< 局部刷新请求 */
} display_req_type_t;

/**
 * @brief 刷新请求封装
 */
typedef struct {
    display_req_type_t type;  /**< 请求类型 */
    union {
        display_frame_desc_t frame;   /**< 全屏帧描述符 */
        display_region_desc_t region; /**< 局部区域描述符 */
    } payload;                       /**< 请求数据载荷 */
} display_request_t;

/**
 * @brief 显示子系统全局状态
 */
static QueueHandle_t s_display_queue;              /**< 刷新请求队列 */
static display_driver_t s_driver;                  /**< 当前注册的驱动 */
static display_result_callback_t s_result_cb;       /**< 结果回调函数 */
static display_metrics_t s_metrics;                /**< 性能指标 */
static bool s_inited;                            /**< 初始化标志 */
static bool s_started;                           /**< 任务启动标志 */
static TaskHandle_t s_display_task_handle;        /**< 显示任务句柄 */
static bool s_refreshing;                        /**< 正在刷新标志 */

#define DISPLAY_HISTORY_SIZE (32U)
static uint32_t s_history[DISPLAY_HISTORY_SIZE];  /**< 刷新耗时历史窗口 */
static uint32_t s_hist_idx;                        /**< 历史窗口写入索引 */
static uint32_t s_hist_count;                      /**< 历史窗口有效数据量 */

/**
 * @brief 帧缓冲
 *
 * 大小：width * height 字节
 * 每字节存储一个像素的颜色索引
 */
static uint8_t *s_framebuffer = NULL;

/**
 * @brief 计算 P95 刷新耗时
 */
static uint32_t display_percentile95(void)
{
    uint32_t copy[DISPLAY_HISTORY_SIZE];
    uint32_t count = s_hist_count;
    uint32_t i;
    uint32_t j;

    if (count == 0U) {
        return 0U;
    }

    for (i = 0U; i < count; i++) {
        copy[i] = s_history[i];
    }

    for (i = 0U; i < count; i++) {
        for (j = i + 1U; j < count; j++) {
            if (copy[j] < copy[i]) {
                uint32_t tmp = copy[i];
                copy[i] = copy[j];
                copy[j] = tmp;
            }
        }
    }

    i = (uint32_t)(((uint64_t)(count - 1U) * 95ULL) / 100ULL);
    return copy[i];
}

/**
 * @brief 更新显示指标
 *
 * 指标只在 display_task 单上下文更新，无需额外同步。
 */
static void display_update_metrics(ea_err_t result, uint32_t elapsed_ms, uint32_t retries)
{
    s_metrics.last_refresh_ms = elapsed_ms;

    if (result == EA_OK) {
        s_metrics.success_count++;
    } else {
        s_metrics.fail_count++;
    }

    s_metrics.retry_count += retries;

    if (s_hist_count < DISPLAY_HISTORY_SIZE) {
        s_hist_count++;
    }
    s_history[s_hist_idx] = elapsed_ms;
    s_hist_idx = (s_hist_idx + 1U) % DISPLAY_HISTORY_SIZE;

    if (s_hist_count > 0U) {
        uint64_t sum = 0;
        for (uint32_t i = 0U; i < s_hist_count; i++) {
            sum += s_history[i];
        }
        s_metrics.avg_refresh_ms = (uint32_t)(sum / s_hist_count);
    }

    s_metrics.p95_refresh_ms = display_percentile95();
}

/**
 * @brief 显示任务主体
 *
 * 独立任务，从队列消费刷新请求，执行驱动回调并处理重试逻辑。
 */
static void display_task(void *arg)
{
    display_request_t req;
    (void)arg;

    ESP_LOGI(DISPLAY_TAG, "Display task started");

    for (;;) {
        if (xQueueReceive(s_display_queue, &req, portMAX_DELAY) == pdTRUE) {
            uint32_t retry;
            ea_err_t rc = EA_ERR_DISP_IO_FAILED;
            uint32_t start_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;

            s_refreshing = true;

            for (retry = 0U; retry <= (uint32_t)CONFIG_EA_DISPLAY_REFRESH_RETRY_MAX; retry++) {
                if (req.type == DISPLAY_REQ_FRAME) {
                    rc = s_driver.refresh_frame(&req.payload.frame);
                } else {
                    rc = s_driver.refresh_region(&req.payload.region);
                }

                if (rc == EA_OK) {
                    break;
                }

                EA_LOGW(DISPLAY_TAG, "Refresh failed, retry=%" PRIu32, retry);
                (void)s_driver.recover();
            }

            s_metrics.submit_count++;
            display_update_metrics(rc, ea_time_elapsed_ms(start_ms), retry);
            if (s_result_cb != NULL) {
                s_result_cb(rc, s_metrics.last_refresh_ms);
            }

            if (rc != EA_OK) {
                EA_LOGE(DISPLAY_TAG, "Refresh request failed after retries");
            }

            s_refreshing = false;
        }
    }
}

ea_err_t display_init(const display_driver_t *driver, display_result_callback_t callback)
{
    if (s_inited) {
        return EA_OK;
    }

    (void)memset(&s_driver, 0, sizeof(s_driver));
    (void)memset(&s_metrics, 0, sizeof(s_metrics));

    {
        const display_driver_t *real_driver = epd_gdep040e01_get_driver();
        if (real_driver != NULL) {
            s_driver = *real_driver;
        }
    }

    if (driver != NULL) {
        if (driver->init != NULL) {
            s_driver.init = driver->init;
        }
        if (driver->refresh_frame != NULL) {
            s_driver.refresh_frame = driver->refresh_frame;
        }
        if (driver->refresh_region != NULL) {
            s_driver.refresh_region = driver->refresh_region;
        }
        if (driver->set_power != NULL) {
            s_driver.set_power = driver->set_power;
        }
        if (driver->recover != NULL) {
            s_driver.recover = driver->recover;
        }
    }

    s_result_cb = callback;

    if (s_driver.init != NULL) {
        ea_err_t err = s_driver.init();
        if (err != EA_OK) {
            EA_LOGE(DISPLAY_TAG, "Driver init failed: %d", err);
            return err;
        }
    }

    s_display_queue = xQueueCreate(CONFIG_EA_DISPLAY_QUEUE_DEPTH, sizeof(display_request_t));
    if (s_display_queue == NULL) {
        EA_LOGE(DISPLAY_TAG, "Failed to create queue");
        return EA_ERR_NO_MEM;
    }

    size_t fb_size = CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT;
    s_framebuffer = malloc(fb_size);
    if (s_framebuffer == NULL) {
        EA_LOGW(DISPLAY_TAG, "Framebuffer alloc failed (%d bytes) - running without framebuffer", fb_size);
        s_framebuffer = NULL;
    } else {
        ESP_LOGI(DISPLAY_TAG, "Framebuffer allocated %d bytes at %p", fb_size, s_framebuffer);
    }

    s_inited = true;
    ESP_LOGI(DISPLAY_TAG, "Display initialized");

    return EA_OK;
}

ea_err_t display_start(void)
{
    if (!s_inited) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (s_started) {
        return EA_OK;
    }

    BaseType_t ret = xTaskCreatePinnedToCore(
        display_task,
        "display",
        CONFIG_EA_DISPLAY_TASK_STACK,
        NULL,
        5,
        &s_display_task_handle,
        1
    );

    if (ret != pdPASS) {
        EA_LOGE(DISPLAY_TAG, "Failed to create display task");
        return EA_ERR_GENERIC;
    }

    s_started = true;
    ESP_LOGI(DISPLAY_TAG, "Display task started");

    return EA_OK;
}

ea_err_t display_refresh_sync(const display_frame_desc_t *frame, uint32_t timeout_ms)
{
    if (!s_inited) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (frame == NULL || frame->data == NULL) {
        return EA_ERR_DISPLAY_PARAM;
    }

    (void)timeout_ms;

    uint32_t start_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
    s_refreshing = true;

    ea_err_t rc = s_driver.refresh_frame(frame);

    s_refreshing = false;

    if (rc == EA_OK) {
        s_metrics.success_count++;
    } else {
        s_metrics.fail_count++;
        (void)s_driver.recover();
    }

    display_update_metrics(rc, ea_time_elapsed_ms(start_ms), 0);

    return rc;
}

ea_err_t display_submit_frame_async(const display_frame_desc_t *frame, uint32_t timeout_ms)
{
    if (!s_inited) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (frame == NULL || frame->data == NULL) {
        return EA_ERR_DISPLAY_PARAM;
    }

    display_request_t req = {
        .type = DISPLAY_REQ_FRAME,
    };
    req.payload.frame = *frame;

    if (xQueueSend(s_display_queue, &req, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return EA_ERR_TIMEOUT;
    }

    return EA_OK;
}

ea_err_t display_submit_region_async(const display_region_desc_t *region, uint32_t timeout_ms)
{
    (void)region;
    (void)timeout_ms;
    return EA_ERR_NOT_SUPPORTED;
}

ea_err_t display_set_power_state(display_power_state_t state)
{
    if (!s_inited) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (s_driver.set_power == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    return s_driver.set_power(state);
}

ea_err_t display_get_metrics(display_metrics_t *out_metrics)
{
    if (out_metrics == NULL) {
        return EA_ERR_DISPLAY_PARAM;
    }

    *out_metrics = s_metrics;
    return EA_OK;
}

ea_err_t display_spi_acquire(uint32_t timeout_ms)
{
    (void)timeout_ms;
    return EA_OK;
}

ea_err_t display_spi_release(void)
{
    return EA_OK;
}

bool display_is_refreshing(void)
{
    return s_refreshing;
}

ea_err_t display_fill_screen(display_color_t color, bool full_refresh)
{
    if (!s_inited || s_framebuffer == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    /**
     * 填充帧缓冲
     */
    memset(s_framebuffer, color, CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT);

    /**
     * 提交刷新
     */
    display_frame_desc_t frame = {
        .data = s_framebuffer,
        .length = CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT,
        .width = CONFIG_EA_DISPLAY_WIDTH,
        .height = CONFIG_EA_DISPLAY_HEIGHT,
        .full_refresh = full_refresh,
        .rotation = DISPLAY_ROTATION_0,
    };

    return display_refresh_sync(&frame, 30000);
}

ea_err_t display_draw_char(uint16_t x, uint16_t y, char ch,
                           display_color_t fg_color, display_color_t bg_color)
{
    if (!s_inited || s_framebuffer == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    const uint8_t *glyph = font_8x16_get(ch);
    if (glyph == NULL) {
        return EA_ERR_DISPLAY_PARAM;
    }

    /**
     * 字库格式：8列 * 16行，每列使用2个字节（上8行+下8行）。
     * glyph[0..7]   对应各列上半区（y:0..7）
     * glyph[8..15]  对应各列下半区（y:8..15）
     */
    for (uint8_t col = 0; col < FONT_8X16_WIDTH; col++) {
        uint8_t top = glyph[col];
        uint8_t bottom = glyph[col + FONT_8X16_WIDTH];

        for (uint8_t row = 0; row < FONT_8X16_HEIGHT; row++) {
            uint8_t bit;
            if (row < 8U) {
                bit = (top >> row) & 0x01U;
            } else {
                bit = (bottom >> (row - 8U)) & 0x01U;
            }
            uint8_t color = bit ? fg_color : bg_color;

            uint16_t px = (uint16_t)(x + col);
            uint16_t py = (uint16_t)(y + row);

            if (px < CONFIG_EA_DISPLAY_WIDTH && py < CONFIG_EA_DISPLAY_HEIGHT) {
                s_framebuffer[py * CONFIG_EA_DISPLAY_WIDTH + px] = color;
            }
        }
    }

    return EA_OK;
}

ea_err_t display_draw_text(uint16_t x, uint16_t y, const char *text,
                           display_color_t fg_color, display_color_t bg_color)
{
    if (!s_inited || s_framebuffer == NULL || text == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    size_t len = strlen(text);
    for (size_t i = 0; i < len; i++) {
        ea_err_t err = display_draw_char(x + i * FONT_8X16_WIDTH, y,
                                        text[i], fg_color, bg_color);
        if (err != EA_OK) {
            return err;
        }
    }

    return EA_OK;
}

static uint8_t display_glyph5x7_row(char ch, uint8_t row)
{
    switch (ch) {
        case 'A': { static const uint8_t p[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; return p[row]; }
        case 'B': { static const uint8_t p[7] = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; return p[row]; }
        case 'C': { static const uint8_t p[7] = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; return p[row]; }
        case 'D': { static const uint8_t p[7] = {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}; return p[row]; }
        case 'E': { static const uint8_t p[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; return p[row]; }
        case 'F': { static const uint8_t p[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}; return p[row]; }
        case 'G': { static const uint8_t p[7] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E}; return p[row]; }
        case 'I': { static const uint8_t p[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x1F}; return p[row]; }
        case 'L': { static const uint8_t p[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}; return p[row]; }
        case 'M': { static const uint8_t p[7] = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; return p[row]; }
        case 'N': { static const uint8_t p[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11}; return p[row]; }
        case 'O': { static const uint8_t p[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; return p[row]; }
        case 'P': { static const uint8_t p[7] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; return p[row]; }
        case 'R': { static const uint8_t p[7] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}; return p[row]; }
        case 'S': { static const uint8_t p[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; return p[row]; }
        case 'T': { static const uint8_t p[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; return p[row]; }
        case 'U': { static const uint8_t p[7] = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}; return p[row]; }
        case 'W': { static const uint8_t p[7] = {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}; return p[row]; }
        case 'Y': { static const uint8_t p[7] = {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}; return p[row]; }
        case 'Z': { static const uint8_t p[7] = {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}; return p[row]; }
        case '0': { static const uint8_t p[7] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}; return p[row]; }
        case '1': { static const uint8_t p[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}; return p[row]; }
        case '2': { static const uint8_t p[7] = {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}; return p[row]; }
        case '3': { static const uint8_t p[7] = {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}; return p[row]; }
        case '4': { static const uint8_t p[7] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}; return p[row]; }
        case '5': { static const uint8_t p[7] = {0x1F,0x10,0x10,0x1E,0x01,0x01,0x1E}; return p[row]; }
        case '6': { static const uint8_t p[7] = {0x0E,0x10,0x10,0x1E,0x11,0x11,0x0E}; return p[row]; }
        case '7': { static const uint8_t p[7] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}; return p[row]; }
        case '8': { static const uint8_t p[7] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}; return p[row]; }
        case '9': { static const uint8_t p[7] = {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E}; return p[row]; }
        case ':': { static const uint8_t p[7] = {0x00,0x04,0x04,0x00,0x04,0x04,0x00}; return p[row]; }
        case '.': { static const uint8_t p[7] = {0x00,0x00,0x00,0x00,0x00,0x04,0x04}; return p[row]; }
        case '/': { static const uint8_t p[7] = {0x01,0x02,0x02,0x04,0x08,0x08,0x10}; return p[row]; }
        case '-': { static const uint8_t p[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; return p[row]; }
        case '_': { static const uint8_t p[7] = {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}; return p[row]; }
        case ' ':
        default:
            return 0x00;
    }
}

ea_err_t display_draw_text_5x7(uint16_t x, uint16_t y, const char *text,
                               uint8_t scale,
                               display_color_t fg_color, display_color_t bg_color)
{
    if (!s_inited || s_framebuffer == NULL || text == NULL || scale == 0U) {
        return EA_ERR_DISPLAY_PARAM;
    }

    for (size_t i = 0; i < strlen(text); i++) {
        char ch = text[i];
        uint16_t char_x = (uint16_t)(x + i * (5U * scale + scale));
        for (uint8_t row = 0; row < 7U; row++) {
            uint8_t bits = display_glyph5x7_row(ch, row);
            for (uint8_t col = 0; col < 5U; col++) {
                uint8_t bit = (bits >> (4U - col)) & 0x01U;
                uint8_t color = bit ? fg_color : bg_color;
                uint16_t px = (uint16_t)(char_x + col * scale);
                uint16_t py = (uint16_t)(y + row * scale);
                for (uint8_t dy = 0; dy < scale; dy++) {
                    for (uint8_t dx = 0; dx < scale; dx++) {
                        uint16_t tx = (uint16_t)(px + dx);
                        uint16_t ty = (uint16_t)(py + dy);
                        if (tx < CONFIG_EA_DISPLAY_WIDTH && ty < CONFIG_EA_DISPLAY_HEIGHT) {
                            s_framebuffer[ty * CONFIG_EA_DISPLAY_WIDTH + tx] = color;
                        }
                    }
                }
            }
        }
    }

    return EA_OK;
}

ea_err_t display_draw_hline(uint16_t x1, uint16_t y, uint16_t x2, display_color_t color)
{
    if (!s_inited || s_framebuffer == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (x1 > x2) {
        uint16_t tmp = x1;
        x1 = x2;
        x2 = tmp;
    }

    for (uint16_t x = x1; x <= x2; x++) {
        if (x < CONFIG_EA_DISPLAY_WIDTH && y < CONFIG_EA_DISPLAY_HEIGHT) {
            s_framebuffer[y * CONFIG_EA_DISPLAY_WIDTH + x] = color;
        }
    }

    return EA_OK;
}

ea_err_t display_draw_vline(uint16_t x, uint16_t y1, uint16_t y2, display_color_t color)
{
    if (!s_inited || s_framebuffer == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    if (y1 > y2) {
        uint16_t tmp = y1;
        y1 = y2;
        y2 = tmp;
    }

    for (uint16_t y = y1; y <= y2; y++) {
        if (x < CONFIG_EA_DISPLAY_WIDTH && y < CONFIG_EA_DISPLAY_HEIGHT) {
            s_framebuffer[y * CONFIG_EA_DISPLAY_WIDTH + x] = color;
        }
    }

    return EA_OK;
}

ea_err_t display_update(bool full_refresh, uint32_t timeout_ms)
{
    if (!s_inited || s_framebuffer == NULL) {
        return EA_ERR_NOT_INITIALIZED;
    }

    display_frame_desc_t frame = {
        .data = s_framebuffer,
        .length = CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT,
        .width = CONFIG_EA_DISPLAY_WIDTH,
        .height = CONFIG_EA_DISPLAY_HEIGHT,
        .full_refresh = full_refresh,
        .rotation = DISPLAY_ROTATION_0,
    };

    return display_refresh_sync(&frame, timeout_ms);
}

uint8_t *display_get_framebuffer(void)
{
    return s_framebuffer;
}

void display_clearFramebuffer(display_color_t color)
{
    if (s_framebuffer != NULL) {
        memset(s_framebuffer, color, CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT);
    }
}
