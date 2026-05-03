/**
 * @file album_offline.h
 * @brief TF 卡离线模式编排接口
 */

#ifndef ALBUM_OFFLINE_H
#define ALBUM_OFFLINE_H

#include <stdbool.h>

#include "ea_err.h"
#include "prov.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化离线模式 GPIO
 *
 * @return 无
 */
void album_offline_gpio_init(void);

/**
 * @brief 检测硬件开关是否要求进入离线模式
 *
 * @return 是否启用离线模式
 */
bool album_offline_is_enabled(void);

/**
 * @brief 检测当前资源模式是否为离线模式
 *
 * @return 是否处于离线资源模式
 */
bool album_offline_is_active_mode(void);

/**
 * @brief 请求进入离线模式并启动离线任务
 *
 * @return 启动结果
 */
ea_err_t album_offline_enter(void);

/**
 * @brief 启动离线模式切换监控任务
 *
 * @param prov 配网上下文
 *
 * @return 启动结果
 */
ea_err_t album_offline_start_monitor_task(prov_ctx_t *prov);

/**
 * @brief 启动离线下一张按钮任务
 *
 * @return 启动结果
 */
ea_err_t album_offline_start_next_button_task(void);

#ifdef __cplusplus
}
#endif

#endif /* ALBUM_OFFLINE_H */
