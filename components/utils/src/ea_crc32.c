/**
 * @file ea_crc32.c
 * @brief CRC32 校验计算实现
 *
 * 本文件实现 CRC32 校验算法。
 * 使用多项式 0xEDB88320（IEEE 802.3 标准的反向表示）。
 */

#include "ea_crc32.h"

#include <stddef.h>
#include <stdint.h>

/**
 * @brief CRC32 多项式（反向表示）
 *
 * IEEE 802.3 标准多项式：0x04C11DB7
 * 反向表示：0xEDB88320
 */
#define EA_CRC32_POLY 0xEDB88320U

/**
 * @brief 内部 CRC32 更新函数
 *
 * 对数据块进行 CRC32 计算，不处理初始值和最终异或。
 *
 * @param crc 当前 CRC 值
 * @param p 数据指针
 * @param len 数据长度
 *
 * @return 更新后的 CRC 值
 */
static uint32_t ea_crc32_update_internal(uint32_t crc, const uint8_t *p, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; bit++) {
            /* 如果最低位为 1，异或多项式后右移；否则直接右移 */
            crc = (crc & 1U) ? ((crc >> 1) ^ EA_CRC32_POLY) : (crc >> 1);
        }
    }
    return crc;
}

uint32_t ea_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    /* CRC32 标准初始值 */
    uint32_t crc = 0xFFFFFFFFU;

    /* 计算并异或最终值 */
    crc = ea_crc32_update_internal(crc, p, len);
    return crc ^ 0xFFFFFFFFU;
}

uint32_t ea_crc32_update(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    return ea_crc32_update_internal(crc, p, len);
}
