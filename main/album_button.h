/**
 * @file album_button.h
 * @brief 相册按键扫描接口
 */

#ifndef ALBUM_BUTTON_H
#define ALBUM_BUTTON_H

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 按钮事件类型
 */
typedef enum {
    ALBUM_BUTTON_EVENT_NONE = 0,           /**< 无事件 */
    ALBUM_BUTTON_EVENT_PRESSED,            /**< GPIO0 按钮按下 */
    ALBUM_BUTTON_EVENT_SHORT_PRESS,        /**< GPIO0 短按释放 */
    ALBUM_BUTTON_EVENT_LONG_PRESS,         /**< GPIO0 长按释放 */
    ALBUM_BUTTON_EVENT_WHITE_REFRESH,      /**< GPIO4 白刷按钮按下 */
} album_button_event_t;

/**
 * @brief 初始化按键 GPIO
 *
 * @return 无
 */
void album_button_init(void);

/**
 * @brief 启动按键扫描任务
 *
 * @return 启动结果
 *   - EA_OK: 启动成功
 *   - EA_ERR_STATE: 任务已经启动
 *   - EA_ERR_NO_MEM: 任务创建失败
 */
ea_err_t album_button_start_task(void);

/**
 * @brief 取出并清除当前按键事件
 *
 * @return 当前待处理事件
 */
album_button_event_t album_button_consume_event(void);

#ifdef __cplusplus
}
#endif

#endif /* ALBUM_BUTTON_H */
