/**
 * @file font_8x16.h
 * @brief ASCII 8x16 位图字体数据
 *
 * 本文件包含 ASCII 字符集（0x20-0x7E）的 8x16 点阵数据。
 *
 * 字体格式：
 *   - 每个字符 16 字节
 *   - 每字节表示一列（8像素），低位在上
 *   - 字符尺寸：8像素宽 × 16像素高
 */

#ifndef FONT_8X16_H
#define FONT_8X16_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 字体数据数组
 *
 * 包含 95 个可打印 ASCII 字符（0x20-0x7E）
 * 每个字符 16 字节，共 1520 字节
 */
extern const uint8_t font_8x16_data[1520];

/**
 * @brief 获取字符点阵数据指针
 *
 * @param ch ASCII 字符（0x20-0x7E）
 *
 * @return 点阵数据指针，16 字节/字符
 */
static inline const uint8_t *font_8x16_get(char ch)
{
    if (ch < 0x20 || ch > 0x7E) {
        return NULL;
    }
    return &font_8x16_data[((uint8_t)ch - 0x20) * 16];
}

/**
 * @brief 字体宽度
 */
#define FONT_8X16_WIDTH 8

/**
 * @brief 字体高度
 */
#define FONT_8X16_HEIGHT 16

#ifdef __cplusplus
}
#endif

#endif
