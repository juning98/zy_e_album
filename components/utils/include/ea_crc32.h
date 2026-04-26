/**
 * @file ea_crc32.h
 * @brief CRC32 校验计算接口
 *
 * 本模块提供 CRC32 校验值的计算功能。
 * CRC32 是一种常用的数据完整性校验算法，
 * 广泛用于数据传输和存储场景。
 *
 * 算法说明：
 *   - 多项式：0xEDB88320（反向表示）
 *   - 初始值：0xFFFFFFFF
 *   - 最终异或：0xFFFFFFFF
 *
 * 使用示例：
 * @code
 *   // 计算单块数据的 CRC32
 *   uint8_t data[1024];
 *   uint32_t crc = ea_crc32(data, sizeof(data));
 *
 *   // 分块计算（用于大文件或流式数据）
 *   uint32_t crc = 0xFFFFFFFF;
 *   crc = ea_crc32_update(crc, chunk1, len1);
 *   crc = ea_crc32_update(crc, chunk2, len2);
 *   crc ^= 0xFFFFFFFF;
 * @endcode
 */

#ifndef EA_CRC32_H
#define EA_CRC32_H

#include <stdint.h>
#include <stddef.h>

/**
 * @brief 计算数据的 CRC32 校验值
 *
 * 对整个数据块计算 CRC32 值。
 * 内部会自动处理初始值和最终异或。
 *
 * @param data 数据指针
 * @param len 数据长度（字节）
 *
 * @return CRC32 校验值
 *
 * @note 如果 data 为 NULL 或 len 为 0，返回 0x00000000
 */
uint32_t ea_crc32(const void *data, size_t len);

/**
 * @brief 增量更新 CRC32 校验值
 *
 * 用于分块计算大块数据的 CRC32。
 * 调用者需要自行处理初始值和最终异或。
 *
 * @param crc 当前 CRC 值（初始调用传入 0xFFFFFFFF）
 * @param data 数据指针
 * @param len 数据长度（字节）
 *
 * @return 更新后的 CRC 值
 *
 * 使用示例：
 * @code
 *   uint32_t crc = 0xFFFFFFFF;
 *   crc = ea_crc32_update(crc, block1, len1);
 *   crc = ea_crc32_update(crc, block2, len2);
 *   crc ^= 0xFFFFFFFF;  // 最终异或
 * @endcode
 */
uint32_t ea_crc32_update(uint32_t crc, const void *data, size_t len);

#endif
