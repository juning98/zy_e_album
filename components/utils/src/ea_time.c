/**
 * @file ea_time.c
 * @brief 时间工具实现
 *
 * 本文件实现时间相关的工具函数。
 */

#include "ea_time.h"

#include <time.h>

#include "esp_log.h"

/**
 * @brief Epoch 偏移量
 *
 * 用于将系统启动时间转换为 Unix 时间戳。
 * 在调用 ea_time_set_epoch() 时设置。
 */
static uint64_t s_epoch_offset = 0;

void ea_time_set_epoch(uint64_t epoch_ms)
{
    /*
     * 计算 epoch 偏移量：
     * epoch_offset = epoch_ms - (当前系统时间 / 1000)
     *
     * 注意：这里使用秒级精度，因为 esp_log_timestamp() 返回毫秒
     */
    s_epoch_offset = epoch_ms - (esp_log_timestamp() / 1000);
}

uint64_t ea_time_get_epoch_ms(void)
{
    /* 如果已设置 epoch 偏移量，使用偏移量计算 */
    if (s_epoch_offset > 0) {
        return esp_log_timestamp() + (s_epoch_offset * 1000);
    }

    /*
     * 未设置偏移量时，尝试读取系统时间。
     * 这需要系统已通过 SNTP 或其他方式同步时间。
     */
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }

    return 0;
}

bool ea_time_is_expired(uint32_t start_ms, uint32_t timeout_ms)
{
    return ea_time_elapsed_ms(start_ms) >= timeout_ms;
}

uint32_t ea_time_elapsed_ms(uint32_t start_ms)
{
    return ea_time_get_ms() - start_ms;
}
