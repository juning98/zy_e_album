/**
 * @file album_display_task.h
 * @brief 服务端显示任务下载与落屏接口
 */

#ifndef ALBUM_DISPLAY_TASK_H
#define ALBUM_DISPLAY_TASK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_client.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 处理显示任务：下载分块数据并刷新屏幕
 *
 * @param task 显示任务信息
 *
 * @return 无
 */
void album_display_task_process(const display_task_info_t *task);

/**
 * @brief 读取最近一次成功显示的任务编码
 *
 * @param out_display_code 输出缓存
 * @param out_len 输出缓存长度
 *
 * @return 是否读取到有效任务编码
 */
bool album_display_task_load_last_code(char *out_display_code, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif /* ALBUM_DISPLAY_TASK_H */
