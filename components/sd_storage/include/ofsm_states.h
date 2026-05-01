/**
 * @file ofsm_states.h
 * @brief 离线状态机状态处理接口定义
 *
 * 本模块定义了各个状态的具体处理函数和上下文结构。
 * 状态处理函数由状态机回调调用，执行实际的业务逻辑。
 *
 * @note 本模块为状态机核心处理逻辑
 *
 * @see ofsm.h
 */

#ifndef OFSM_STATES_H
#define OFSM_STATES_H

#include <stdbool.h>
#include <stdint.h>

#include "ofsm.h"
#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 常量定义 ==================== */

/** 默认播放间隔（毫秒） */
#ifndef DEFAULT_PLAY_INTERVAL_MS
#define DEFAULT_PLAY_INTERVAL_MS 60000
#endif

/* ==================== 枚举定义 ==================== */

/**
 * @brief 离线模式错误类型枚举
 *
 * 定义各种错误情况，用于错误提示界面显示。
 */
typedef enum {
    OFSM_ERROR_NONE = 0,        /**< 无错误 */
    OFSM_ERROR_SD_INIT,         /**< SD 卡初始化失败 */
    OFSM_ERROR_NO_SD,           /**< SD 卡未插入 */
    OFSM_ERROR_NO_PLAYLIST,     /**< 无播放列表 */
    OFSM_ERROR_NO_IMAGES,       /**< 无图片 */
    OFSM_ERROR_FILE_NOT_FOUND,  /**< 图片文件未找到 */
    OFSM_ERROR_FILE_READ,       /**< 图片文件读取失败 */
    OFSM_ERROR_DISPLAY          /**< 显示刷新失败 */
} ofsm_error_type_t;

/* ==================== 结构体定义 ==================== */

/**
 * @brief 状态处理上下文结构体
 *
 * 包含状态处理所需的所有上下文信息。
 */
typedef struct {
    uint32_t play_interval_ms;      /**< 播放间隔（毫秒） */
    uint16_t current_width;         /**< 当前图片宽度 */
    uint16_t current_height;        /**< 当前图片高度 */
    uint16_t current_rotation;      /**< 当前图片旋转角度 (0/90/180/270) */
    ofsm_error_type_t last_error;   /**< 最后一次错误类型 */
    bool sd_inserted;               /**< SD 卡是否插入 */
} ofsm_states_ctx_t;

/* ==================== 公开 API ==================== */

/**
 * @brief 初始化状态处理模块
 *
 * 初始化状态处理模块内部数据结构，准备开始状态处理。
 *
 * @param[in] ctx 状态处理上下文指针
 *
 * @return 初始化结果
 *   - EA_OK: 初始化成功
 *   - EA_ERR_INVALID: 参数无效
 *   - EA_ERR_NO_MEM: 内存不足
 *
 * @note 必须在状态机启动前调用
 */
ea_err_t ofsm_states_init(const ofsm_states_ctx_t *ctx);

/**
 * @brief 反初始化状态处理模块
 *
 * 释放状态处理模块资源。
 *
 * @return 操作结果
 */
ea_err_t ofsm_states_deinit(void);

/**
 * @brief 状态处理函数
 *
 * 处理状态转换后的业务逻辑。
 *
 * @param[in] state 当前状态
 * @param[in] prev_state 前一个状态
 * @param[in] event 触发转换的事件
 *
 * @return 操作结果
 */
ea_err_t ofsm_state_handler(ofsm_state_t state,
                            ofsm_state_t prev_state,
                            ofsm_event_t event);

/**
 * @brief 获取最后一次错误类型
 *
 * @return 最后一次错误类型
 */
ofsm_error_type_t ofsm_states_get_last_error(void);

/**
 * @brief 设置播放间隔
 *
 * @param[in] interval_ms 播放间隔（毫秒）
 */
void ofsm_states_set_play_interval(uint32_t interval_ms);

#ifdef __cplusplus
}
#endif

#endif /* OFSM_STATES_H */
