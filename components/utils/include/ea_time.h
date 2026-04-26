/**
 * @file ea_time.h
 * @brief 时间工具接口
 *
 * 本模块提供时间相关的工具函数，包括：
 *   - 毫秒级时间戳获取
 *   - 延时函数
 *   - Unix 时间戳（epoch）管理
 *   - 超时判断
 *
 * 时间来源：
 *   - 系统启动时间：基于 FreeRTOS tick 计算
 *   - Unix 时间戳：需要通过 SNTP 或其他方式同步后设置
 *
 * 使用示例：
 * @code
 *   // 获取当前毫秒时间戳
 *   uint32_t start = ea_time_get_ms();
 *
 *   // 执行操作
 *   do_something();
 *
 *   // 计算耗时
 *   uint32_t elapsed = ea_time_elapsed_ms(start);
 *   ESP_LOGI(TAG, "Operation took %u ms", elapsed);
 *
 *   // 检查是否超时
 *   if (ea_time_is_expired(start, 5000)) {
 *       ESP_LOGW(TAG, "Operation timeout");
 *   }
 * @endcode
 */

#ifndef EA_TIME_H
#define EA_TIME_H

#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/**
 * @brief 获取当前毫秒时间戳
 *
 * 返回系统启动以来的毫秒数。
 * 基于 FreeRTOS tick 计算，精度取决于 portTICK_PERIOD_MS。
 *
 * @return 毫秒时间戳
 *
 * @note 此时间戳会在约 49.7 天后溢出（uint32_t）
 */
static inline uint32_t ea_time_get_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/**
 * @brief 毫秒级延时
 *
 * 阻塞当前任务指定的毫秒数。
 *
 * @param ms 延时时间（毫秒）
 */
static inline void ea_time_delay_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

/**
 * @brief 获取 Unix 时间戳（毫秒）
 *
 * 返回自 1970-01-01 00:00:00 UTC 以来的毫秒数。
 * 需要先调用 ea_time_set_epoch() 设置时间基准。
 *
 * @return Unix 时间戳（毫秒），未设置时返回 0
 *
 * @note 如果未设置 epoch，会尝试读取系统时间
 */
uint64_t ea_time_get_epoch_ms(void);

/**
 * @brief 设置 Unix 时间基准
 *
 * 设置当前时间的 Unix 时间戳。
 * 通常在 SNTP 同步成功后调用。
 *
 * @param epoch_ms Unix 时间戳（毫秒）
 *
 * 使用示例：
 * @code
 *   // SNTP 同步成功后
 *   uint64_t epoch_ms = sntp_get_time_ms();
 *   ea_time_set_epoch(epoch_ms);
 * @endcode
 */
void ea_time_set_epoch(uint64_t epoch_ms);

/**
 * @brief 判断是否已超时
 *
 * 检查从 start_ms 开始经过的时间是否超过 timeout_ms。
 *
 * @param start_ms 起始时间戳（毫秒）
 * @param timeout_ms 超时时间（毫秒）
 *
 * @return true 表示已超时，false 表示未超时
 *
 * 使用示例：
 * @code
 *   uint32_t start = ea_time_get_ms();
 *   while (!condition_met()) {
 *       if (ea_time_is_expired(start, 5000)) {
 *           return EA_ERR_TIMEOUT;
 *       }
 *       ea_time_delay_ms(100);
 *   }
 * @endcode
 */
bool ea_time_is_expired(uint32_t start_ms, uint32_t timeout_ms);

/**
 * @brief 计算经过的时间
 *
 * 计算从 start_ms 到现在经过的毫秒数。
 * 正确处理 uint32_t 溢出情况。
 *
 * @param start_ms 起始时间戳（毫秒）
 *
 * @return 经过的毫秒数
 */
uint32_t ea_time_elapsed_ms(uint32_t start_ms);

#endif
