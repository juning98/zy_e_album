/**
 * @file ofsm.h
 * @brief 离线状态机接口定义
 *
 * 本模块定义了 TF 卡离线模式的状态机框架。
 * 状态机负责管理设备在离线状态下的行为，包括图片加载、
 * 显示切换、错误恢复等功能。
 *
 * 架构说明：
 *   - 状态机采用事件驱动模型，通过事件触发状态转换
 *   - 支持安全切换点检查，确保资源保护
 *   - 与 app_resource 模块协作，实现资源的安全访问
 *
 * @note 本组件为 TF 卡离线模式核心模块
 *
 * @see app_resource.h
 */

#ifndef OFSM_H
#define OFSM_H

#include <stdbool.h>
#include <stdint.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 状态机状态枚举
 *
 * 定义状态机所有可能的状态，用于跟踪设备离线模式下的运行状态。
 */
typedef enum {
    OFSM_STATE_INIT = 0,        /**< 初始化状态：系统启动，资源初始化中 */
    OFSM_STATE_INIT_FAILED,     /**< 初始化失败：资源初始化失败，等待恢复 */
    OFSM_STATE_IDLE,            /**< 空闲状态：正常待机，等待事件触发 */
    OFSM_STATE_LOADING,         /**< 加载状态：正在从 SD 卡加载图片 */
    OFSM_STATE_DISPLAY,         /**< 显示状态：正在刷新屏幕显示 */
    OFSM_STATE_ERROR,           /**< 错误状态：发生错误，等待恢复或重试 */
    OFSM_STATE_SHUTDOWN         /**< 关闭状态：状态机停止运行 */
} ofsm_state_t;

/**
 * @brief 状态机事件枚举
 *
 * 定义状态机可接收的所有事件类型。
 */
typedef enum {
    OFSM_EVENT_TIMER = 0,       /**< 定时器事件：轮询超时或定时触发 */
    OFSM_EVENT_BUTTON_NEXT,     /**< 按钮事件：用户按下下一张按钮 */
    OFSM_EVENT_SD_INSERTED,     /**< SD 卡事件：检测到 SD 卡插入 */
    OFSM_EVENT_SD_REMOVED,      /**< SD 卡事件：检测到 SD 卡移除 */
    OFSM_EVENT_LOAD_COMPLETE,   /**< 加载完成事件：图片加载成功 */
    OFSM_EVENT_LOAD_FAILED,     /**< 加载失败事件：图片加载失败 */
    OFSM_EVENT_DISPLAY_DONE,    /**< 显示完成事件：屏幕刷新完成 */
    OFSM_EVENT_MODE_SWITCH,     /**< 模式切换事件：切换在线/离线模式 */
    OFSM_EVENT_RECOVER          /**< 恢复事件：从错误状态恢复 */
} ofsm_event_t;

/**
 * @brief 状态配置结构体
 *
 * 定义每个状态的配置参数，包括超时、重试次数等。
 */
typedef struct {
    uint32_t timeout_ms;        /**< 状态超时时间（毫秒） */
    uint32_t retry_count;       /**< 最大重试次数 */
    uint32_t retry_delay_ms;    /**< 重试间隔（毫秒） */
    bool allow_interrupt;       /**< 是否允许中断当前状态 */
} ofsm_state_config_t;

/**
 * @brief 状态机配置结构体
 *
 * 包含状态机初始化所需的全部配置参数。
 */
typedef struct {
    const ofsm_state_config_t *state_configs;   /**< 各状态配置数组 */
    uint32_t state_config_count;                 /**< 状态配置数量 */
    uint32_t default_timeout_ms;                 /**< 默认超时时间 */
    uint32_t event_queue_size;                   /**< 事件队列大小 */
} ofsm_config_t;

/**
 * @brief 状态转换回调函数类型
 *
 * @param old_state 旧状态
 * @param new_state 新状态
 * @param event     触发转换的事件
 * @param user_data 用户数据指针
 */
typedef void (*ofsm_transition_callback_t)(ofsm_state_t old_state,
                                            ofsm_state_t new_state,
                                            ofsm_event_t event,
                                            void *user_data);

/**
 * @brief 初始化状态机
 *
 * 初始化状态机内部数据结构，注册状态配置。
 *
 * @param config 状态机配置结构体指针
 * @param callback 状态转换回调函数，可为 NULL
 * @param user_data 回调函数用户数据指针
 *
 * @return 初始化结果
 *   - EA_OK: 初始化成功
 *   - EA_ERR_INVALID: 参数无效
 *   - EA_ERR_NO_MEM: 内存不足
 *
 * @note 必须在调用其他状态机函数前先调用此函数
 */
ea_err_t ofsm_init(const ofsm_config_t *config,
                   ofsm_transition_callback_t callback,
                   void *user_data);

/**
 * @brief 启动状态机
 *
 * 启动状态机运行，开始接收和处理事件。
 *
 * @return 启动结果
 *   - EA_OK: 启动成功
 *   - EA_ERR_NOT_INITIALIZED: 未初始化
 *   - EA_ERR_STATE: 状态机已在运行
 */
ea_err_t ofsm_start(void);

/**
 * @brief 停止状态机
 *
 * 停止状态机运行，清理资源。
 *
 * @return 停止结果
 *   - EA_OK: 停止成功
 *   - EA_ERR_NOT_INITIALIZED: 未初始化
 */
ea_err_t ofsm_stop(void);

/**
 * @brief 发送事件到状态机
 *
 * 将事件发送到状态机事件队列，等待处理。
 *
 * @param event 要发送的事件
 * @param timeout_ms 入队等待超时时间（毫秒）
 *
 * @return 发送结果
 *   - EA_OK: 发送成功
 *   - EA_ERR_TIMEOUT: 队列满，等待超时
 *   - EA_ERR_INVALID_STATE: 状态机未运行
 */
ea_err_t ofsm_send_event(ofsm_event_t event, uint32_t timeout_ms);

/**
 * @brief 获取当前状态
 *
 * 返回状态机当前所处状态。
 *
 * @return 当前状态
 *
 * @note 如果状态机未初始化，返回 OFSM_STATE_INIT
 */
ofsm_state_t ofsm_get_state(void);

/**
 * @brief 检查当前是否为安全切换点
 *
 * 判断当前状态是否允许进行资源切换操作。
 * 安全切换点：IDLE、DISPLAY 状态下可以安全切换资源。
 *
 * @return 是否为安全切换点
 *   - true: 可以安全切换
 *   - false: 不允许切换，需要等待
 *
 * @note 用于 app_resource 模块判断是否可以安全释放/获取资源
 */
bool ofsm_is_safe_switch_point(void);

/**
 * @brief 将状态转换为字符串
 *
 * @param state 状态枚举值
 *
 * @return 状态对应的字符串描述
 */
const char *ofsm_state_to_str(ofsm_state_t state);

/**
 * @brief 将事件转换为字符串
 *
 * @param event 事件枚举值
 *
 * @return 事件对应的字符串描述
 */
const char *ofsm_event_to_str(ofsm_event_t event);

#ifdef __cplusplus
}
#endif

#endif /* OFSM_H */
