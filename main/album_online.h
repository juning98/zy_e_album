/**
 * @file album_online.h
 * @brief 在线注册、心跳与显示任务编排接口
 */

#ifndef ALBUM_ONLINE_H
#define ALBUM_ONLINE_H

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 启动在线注册/心跳任务
 *
 * @return 启动结果
 *   - EA_OK: 启动成功或任务已运行
 *   - EA_ERR_NO_MEM: 任务创建失败
 */
ea_err_t album_online_start_task(void);

/**
 * @brief 标记在线任务未运行
 *
 * @return 无
 *
 * @note 用于配网失败或重新进入配网时恢复任务启动门闩。
 */
void album_online_mark_stopped(void);

/**
 * @brief 请求在线任务立即拉取最新显示任务
 *
 * @return 无
 */
void album_online_request_force_pull(void);

#ifdef __cplusplus
}
#endif

#endif /* ALBUM_ONLINE_H */
