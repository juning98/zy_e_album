/**
 * @file font.c
 * @brief 字体渲染实现
 *
 * 本模块提供基于位图字体的文字绘制功能。
 * 支持 8x16 像素的 ASCII 字符绘制。
 */

#include "display.h"
#include "font_8x16.h"

#include <stddef.h>
#include <string.h>

#define FONT_TAG "font"

/**
 * @brief 静态帧缓冲指针（由 display.c 提供）
 */
static uint8_t *s_framebuffer = NULL;

/**
 * @brief 屏幕尺寸（由 display.c 设置）
 */
static uint16_t s_screen_width = CONFIG_EA_DISPLAY_WIDTH;
static uint16_t s_screen_height = CONFIG_EA_DISPLAY_HEIGHT;

/**
 * @brief 设置帧缓冲指针
 *
 * @param fb 帧缓冲指针
 */
void font_set_framebuffer(uint8_t *fb)
{
    s_framebuffer = fb;
}

/**
 * @brief 设置屏幕尺寸
 *
 * @param width 屏幕宽度
 * @param height 屏幕高度
 */
void font_set_screen_size(uint16_t width, uint16_t height)
{
    s_screen_width = width;
    s_screen_height = height;
}

/**
 * @brief 检查坐标是否在屏幕范围内
 *
 * @param x X坐标
 * @param y Y坐标
 *
 * @return true=在范围内
 */
static inline bool font_in_bounds(uint16_t x, uint16_t y)
{
    return (x < s_screen_width) && (y < s_screen_height);
}

/**
 * @brief 在帧缓冲中设置像素颜色
 *
 * @param x X坐标
 * @param y Y坐标
 * @param color 颜色值
 */
static inline void font_set_pixel(uint16_t x, uint16_t y, uint8_t color)
{
    if (!font_in_bounds(x, y)) {
        return;
    }
    s_framebuffer[y * s_screen_width + x] = color;
}

/**
 * @brief 获取帧缓冲中像素颜色
 *
 * @param x X坐标
 * @param y Y坐标
 *
 * @return 颜色值
 */
static inline uint8_t font_get_pixel(uint16_t x, uint16_t y)
{
    if (!font_in_bounds(x, y)) {
        return 0;
    }
    return s_framebuffer[y * s_screen_width + x];
}

ea_err_t display_draw_char(uint16_t x, uint16_t y, char ch,
                           display_color_t fg_color, display_color_t bg_color)
{
    if (s_framebuffer == NULL) {
        return EA_ERR_INVALID_STATE;
    }

    /**
     * 获取字符点阵数据
     * 每个字符 16 字节，每字节代表一列（8像素）
     * 字节低位在上
     */
    const uint8_t *glyph = font_8x16_get(ch);
    if (glyph == NULL) {
        return EA_ERR_DISPLAY_PARAM;
    }

    /**
     * 绘制逻辑：
     * 1. 遍历字符的每一列（8列）
     * 2. 遍历每一列的每一行（8行）
     * 3. 根据位值设置前景色或背景色
     */
    for (uint8_t col = 0; col < FONT_8X16_WIDTH; col++) {
        uint8_t bitmap = glyph[col];

        for (uint8_t row = 0; row < FONT_8X16_HEIGHT; row++) {
            /**
             * bitmap 的每一位对应一个像素
             * 位0对应像素0（顶部），位7对应像素7（底部）
             */
            uint8_t bit = (bitmap >> row) & 0x01;
            uint8_t color = bit ? fg_color : bg_color;

            font_set_pixel(x + col, y + row, color);
        }
    }

    return EA_OK;
}

ea_err_t display_draw_text(uint16_t x, uint16_t y, const char *text,
                           display_color_t fg_color, display_color_t bg_color)
{
    if (s_framebuffer == NULL || text == NULL) {
        return EA_ERR_INVALID_STATE;
    }

    /**
     * 逐字符绘制，每个字符宽度为 FONT_8X16_WIDTH
     */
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

ea_err_t display_draw_hline(uint16_t x1, uint16_t y, uint16_t x2, display_color_t color)
{
    if (s_framebuffer == NULL) {
        return EA_ERR_INVALID_STATE;
    }

    if (x1 > x2) {
        uint16_t tmp = x1;
        x1 = x2;
        x2 = tmp;
    }

    for (uint16_t x = x1; x <= x2; x++) {
        font_set_pixel(x, y, color);
    }

    return EA_OK;
}

ea_err_t display_draw_vline(uint16_t x, uint16_t y1, uint16_t y2, display_color_t color)
{
    if (s_framebuffer == NULL) {
        return EA_ERR_INVALID_STATE;
    }

    if (y1 > y2) {
        uint16_t tmp = y1;
        y1 = y2;
        y2 = tmp;
    }

    for (uint16_t y = y1; y <= y2; y++) {
        font_set_pixel(x, y, color);
    }

    return EA_OK;
}
