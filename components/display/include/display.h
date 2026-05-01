/**
 * @file display.h
 * @brief 显示子系统公共接口
 *
 * 本模块负责电子墨水屏的刷新调度，对上层（app_core）提供异步刷新接口。
 *
 * 架构说明：
 *   - display_task：独立任务，从队列消费刷新请求并执行
 *   - 驱动抽象：display_driver_t 屏蔽具体硬件差异
 *   - SPI 仲裁：多设备共享 SPI 总线时需通过 ea_spi_arbiter 协调
 *
 * @note 本组件支持 GDEP040E01 6色电子墨水屏 (400x600 逻辑坐标)
 *
 * @see epd_gdep040e01.h
 */

#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 屏幕电源状态
 */
typedef enum {
    DISPLAY_POWER_OFF = 0,   /**< 屏幕断电 */
    DISPLAY_POWER_ON = 1,    /**< 屏幕正常工作 */
    DISPLAY_POWER_SLEEP = 2  /**< 屏幕进入休眠 */
} display_power_state_t;

/**
 * @brief 颜色定义
 *
 * GDEP040E01 支持 6 色：黑、白、黄、红、蓝、绿
 * 每像素使用 1 字节存储颜色索引
 */
typedef enum {
    DISPLAY_COLOR_BLACK = 0x00,   /**< 黑色 */
    DISPLAY_COLOR_WHITE = 0x11,   /**< 白色 */
    DISPLAY_COLOR_YELLOW = 0x22,  /**< 黄色 */
    DISPLAY_COLOR_RED = 0x33,    /**< 红色 */
    DISPLAY_COLOR_BLUE = 0x55,   /**< 蓝色 */
    DISPLAY_COLOR_GREEN = 0x66,  /**< 绿色 */
} display_color_t;

/**
 * @brief 显示旋转角度定义
 */
typedef enum {
    DISPLAY_ROTATION_0 = 0,    /**< 不旋转 */
    DISPLAY_ROTATION_90 = 90,  /**< 顺时针90度 */
    DISPLAY_ROTATION_180 = 180,/**< 顺时针180度 */
    DISPLAY_ROTATION_270 = 270 /**< 顺时针270度 */
} display_rotation_t;

/**
 * @brief 全屏刷新描述符
 *
 * 像素格式：每像素 1 字节颜色索引
 * 颜色定义：见 display_color_t
 *
 * @note 帧缓冲大小 = width * height 字节
 *       GDEP040E01 实际传输时 2 像素打包为 1 字节
 */
typedef struct {
    const uint8_t *data;  /**< 像素数据起始地址 */
    size_t length;        /**< 数据长度（字节），通常为 width * height */
    uint16_t width;       /**< 图像宽度 */
    uint16_t height;      /**< 图像高度 */
    bool full_refresh;    /**< 是否全屏刷新（全刷=true，局部刷新=false） */
    display_rotation_t rotation; /**< 显示旋转角度（由服务端元数据透传） */
} display_frame_desc_t;

/**
 * @brief 局部刷新描述符
 *
 * @note v1.0 暂不支持局部刷新
 */
typedef struct {
    uint16_t x;      /**< 区域左上角 X 坐标 */
    uint16_t y;      /**< 区域左上角 Y 坐标 */
    uint16_t width;  /**< 区域宽度 */
    uint16_t height; /**< 区域高度 */
    const uint8_t *data;  /**< 像素数据 */
    size_t length;        /**< 数据长度 */
} display_region_desc_t;

/**
 * @brief 显示性能指标
 */
typedef struct {
    uint32_t submit_count;    /**< 累计提交次数 */
    uint32_t success_count;   /**< 成功次数 */
    uint32_t fail_count;      /**< 失败次数 */
    uint32_t retry_count;     /**< 累计重试次数 */
    uint32_t avg_refresh_ms;  /**< 平均刷新耗时（毫秒） */
    uint32_t p95_refresh_ms;  /**< P95 刷新耗时（毫秒） */
    uint32_t last_refresh_ms; /**< 最近一次刷新耗时（毫秒） */
} display_metrics_t;

/**
 * @brief 硬件驱动抽象接口
 */
typedef struct {
    ea_err_t (*init)(void);                                          /**< 驱动初始化 */
    ea_err_t (*refresh_frame)(const display_frame_desc_t *frame);  /**< 全屏刷新 */
    ea_err_t (*refresh_region)(const display_region_desc_t *region);/**< 局部刷新 */
    ea_err_t (*set_power)(display_power_state_t state);             /**< 电源控制 */
    ea_err_t (*recover)(void);                                      /**< 故障恢复 */
} display_driver_t;

/**
 * @brief 刷新结果回调
 *
 * @param result_code 刷新结果（EA_OK=成功）
 * @param elapsed_ms 刷新耗时（毫秒）
 */
typedef void (*display_result_callback_t)(ea_err_t result_code, uint32_t elapsed_ms);

/**
 * @brief 初始化显示模块
 *
 * @param driver 硬件驱动结构体指针，NULL 则使用默认驱动（GDEP040E01）
 * @param callback 刷新结果回调函数，可为 NULL
 *
 * @return 初始化结果
 *
 * @note 该函数会注册默认驱动，如果 driver 不为 NULL，
 *       则使用传入的驱动替换默认驱动
 */
ea_err_t display_init(const display_driver_t *driver, display_result_callback_t callback);

/**
 * @brief 启动显示任务
 *
 * 调用此函数后，显示任务开始运行，接收刷新请求。
 *
 * @return 启动结果
 */
ea_err_t display_start(void);

/**
 * @brief 同步全屏刷新
 *
 * 阻塞等待直到刷新完成或超时。
 *
 * @param frame 帧描述符
 * @param timeout_ms 超时时间（毫秒）
 *
 * @return 成功返回 EA_OK
 */
ea_err_t display_refresh_sync(const display_frame_desc_t *frame, uint32_t timeout_ms);

/**
 * @brief 异步提交全屏刷新请求
 *
 * @param frame 帧描述符
 * @param timeout_ms 入队等待超时（毫秒）
 *
 * @return 成功入队返回 EA_OK，队列满返回错误
 */
ea_err_t display_submit_frame_async(const display_frame_desc_t *frame, uint32_t timeout_ms);

/**
 * @brief 异步提交局部刷新请求
 *
 * @param region 区域描述符
 * @param timeout_ms 入队等待超时（毫秒）
 *
 * @return 成功入队返回 EA_OK
 *
 * @note v1.0 暂不支持，返回 EA_ERR_NOT_SUPPORTED
 */
ea_err_t display_submit_region_async(const display_region_desc_t *region, uint32_t timeout_ms);

/**
 * @brief 设置屏幕电源状态
 *
 * @param state 电源状态
 *
 * @return 操作结果
 */
ea_err_t display_set_power_state(display_power_state_t state);

/**
 * @brief 获取显示指标快照
 *
 * @param out_metrics 输出指标结构体指针
 *
 * @return 操作结果
 */
ea_err_t display_get_metrics(display_metrics_t *out_metrics);

/**
 * @brief SPI 总线申请
 *
 * 多设备共享 SPI 总线时，需要先申请总线使用权。
 *
 * @param timeout_ms 等待超时（毫秒）
 *
 * @return 申请成功返回 EA_OK
 */
ea_err_t display_spi_acquire(uint32_t timeout_ms);

/**
 * @brief SPI 总线释放
 *
 * 释放之前申请 SPI 总线使用权。
 *
 * @return 释放成功返回 EA_OK
 */
ea_err_t display_spi_release(void);

/**
 * @brief 检查显示是否正在刷新
 *
 * @return 正在刷新返回 true，否则返回 false
 */
bool display_is_refreshing(void);

/**
 * @brief 填充整个屏幕为指定颜色（同步）
 *
 * @param color 填充颜色
 * @param full_refresh 是否全屏刷新
 *
 * @return 操作结果
 */
ea_err_t display_fill_screen(display_color_t color, bool full_refresh);

/**
 * @brief 绘制单个字符
 *
 * @param x 字符左上角 X 坐标
 * @param y 字符左上角 Y 坐标
 * @param ch 要绘制的字符（ASCII 0x20-0x7E）
 * @param fg_color 前景色（文字颜色）
 * @param bg_color 背景色
 *
 * @return 操作结果
 */
ea_err_t display_draw_char(uint16_t x, uint16_t y, char ch,
                           display_color_t fg_color, display_color_t bg_color);

/**
 * @brief 绘制文本字符串
 *
 * @param x 文本左上角 X 坐标
 * @param y 文本左上角 Y 坐标
 * @param text 要绘制的文本字符串
 * @param fg_color 前景色（文字颜色）
 * @param bg_color 背景色
 *
 * @return 操作结果
 */
ea_err_t display_draw_text(uint16_t x, uint16_t y, const char *text,
                           display_color_t fg_color, display_color_t bg_color);

/**
 * @brief 使用 5x7 字库绘制缩放文本
 *
 * @param x 文本左上角 X 坐标
 * @param y 文本左上角 Y 坐标
 * @param text 要绘制的文本字符串
 * @param scale 缩放倍数（>=1）
 * @param fg_color 前景色
 * @param bg_color 背景色
 *
 * @return 操作结果
 */
ea_err_t display_draw_text_5x7(uint16_t x, uint16_t y, const char *text,
                               uint8_t scale,
                               display_color_t fg_color, display_color_t bg_color);

/**
 * @brief 绘制水平线
 *
 * @param x1 起点 X 坐标
 * @param y  Y 坐标
 * @param x2 终点 X 坐标
 * @param color 线条颜色
 *
 * @return 操作结果
 */
ea_err_t display_draw_hline(uint16_t x1, uint16_t y, uint16_t x2, display_color_t color);

/**
 * @brief 绘制垂直线
 *
 * @param x  X 坐标
 * @param y1 起点 Y 坐标
 * @param y2 终点 Y 坐标
 * @param color 线条颜色
 *
 * @return 操作结果
 */
ea_err_t display_draw_vline(uint16_t x, uint16_t y1, uint16_t y2, display_color_t color);

/**
 * @brief 提交当前帧缓冲到屏幕刷新
 *
 * 使用 display_get_framebuffer() 获取帧缓冲，绘制完成后调用此函数刷新。
 *
 * @param full_refresh 是否全屏刷新
 * @param timeout_ms 超时时间（毫秒）
 *
 * @return 操作结果
 */
ea_err_t display_update(bool full_refresh, uint32_t timeout_ms);

/**
 * @brief 获取帧缓冲指针
 *
 * 帧缓冲格式：每像素 1 字节，颜色索引见 display_color_t
 * 帧缓冲大小：CONFIG_EA_DISPLAY_WIDTH * CONFIG_EA_DISPLAY_HEIGHT 字节
 *
 * @return 帧缓冲指针，失败返回 NULL
 */
uint8_t *display_get_framebuffer(void);

/**
 * @brief 清空帧缓冲为指定颜色
 *
 * @param color 清空使用的颜色
 */
void display_clearFramebuffer(display_color_t color);

#ifdef __cplusplus
}
#endif

#endif
