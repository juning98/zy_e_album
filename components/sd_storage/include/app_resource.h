/**
 * @file app_resource.h
 * @brief 应用资源保护接口定义
 *
 * 本模块定义了离线模式的资源保护机制，确保在多任务环境下
 * 对共享资源（帧缓冲、SD 卡等）的安全访问。
 *
 * 架构说明：
 *   - 帧缓冲保护：通过互斥锁保护帧缓冲的读写
 *   - 状态保护：状态机状态变更需要持有状态锁
 *   - 临界区：提供临界区进入/退出接口，确保原子操作
 *   - 模式切换：支持在线/离线模式的安全切换
 *
 * @note 本组件与状态机 (ofsm) 协作，实现资源的安全管理
 *
 * @see ofsm.h
 */

#ifndef APP_RESOURCE_H
#define APP_RESOURCE_H

#include <stdbool.h>
#include <stdint.h>

#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 帧缓冲上下文结构体
 *
 * 管理帧缓冲的访问权限和状态信息。
 */
typedef struct {
    void *mutex;               /**< 互斥锁句柄（实际类型为 SemaphoreHandle_t） */
    uint8_t *buffer;           /**< 帧缓冲指针 */
    size_t size;               /**< 帧缓冲大小（字节） */
    bool in_use;               /**< 是否正在使用 */
    uint32_t owner_task_id;    /**< 持有者任务 ID（用于调试） */
} frame_buffer_ctx_t;

/**
 * @brief 离线资源管理结构体
 *
 * 管理离线模式下所有需要保护的资源。
 */
typedef struct {
    void *state_lock;          /**< 状态锁（保护状态机状态） */
    void *frame_lock;          /**< 帧缓冲锁（保护帧缓冲访问） */
    bool in_critical_section;  /**< 是否处于临界区 */
    uint32_t critical_nest_count; /**< 临界区嵌套计数 */
} offline_resource_t;

/**
 * @brief 模式类型枚举
 */
typedef enum {
    APP_MODE_ONLINE = 0,       /**< 在线模式：从服务器拉取图片 */
    APP_MODE_OFFLINE = 1       /**< 离线模式：从 SD 卡加载图片 */
} app_mode_t;

/**
 * @brief 模式切换请求结果枚举
 */
typedef enum {
    MODE_SWITCH_GRANTED = 0,   /**< 切换请求已批准 */
    MODE_SWITCH_DENIED = 1,    /**< 切换请求被拒绝（资源被占用） */
    MODE_SWITCH_PENDING = 2    /**< 切换请求待处理（等待安全切换点） */
} mode_switch_result_t;

/**
 * @brief 模式切换回调函数类型
 *
 * @param new_mode 新模式
 * @param user_data 用户数据指针
 */
typedef void (*mode_switch_callback_t)(app_mode_t new_mode, void *user_data);

/**
 * @brief 初始化资源管理模块
 *
 * 初始化互斥锁、信号量等同步原语。
 *
 * @param frame_buffer_size 帧缓冲大小（字节）
 *
 * @return 初始化结果
 *   - EA_OK: 初始化成功
 *   - EA_ERR_NO_MEM: 内存不足
 *   - EA_ERR_STATE: 已初始化
 */
ea_err_t app_resource_init(size_t frame_buffer_size);

/**
 * @brief 反初始化资源管理模块
 *
 * 释放所有同步原语和资源。
 *
 * @return 操作结果
 */
ea_err_t app_resource_deinit(void);

/**
 * @brief 获取帧缓冲上下文
 *
 * 返回帧缓冲上下文结构体指针，用于查询状态。
 *
 * @return 帧缓冲上下文指针，未初始化返回 NULL
 */
const frame_buffer_ctx_t *app_resource_get_frame_buffer_ctx(void);

/**
 * @brief 申请帧缓冲使用权
 *
 * 申请帧缓冲的独占访问权，成功后可安全读写帧缓冲。
 *
 * @param timeout_ms 等待超时时间（毫秒），0 表示不等待
 * @param out_buffer 输出参数，返回帧缓冲指针
 * @param out_size 输出参数，返回帧缓冲大小
 *
 * @return 申请结果
 *   - EA_OK: 申请成功
 *   - EA_ERR_TIMEOUT: 等待超时
 *   - EA_ERR_NOT_INITIALIZED: 模块未初始化
 *
 * @note 申请成功后必须调用 release_frame_buffer() 释放
 */
ea_err_t acquire_frame_buffer(uint32_t timeout_ms,
                              uint8_t **out_buffer,
                              size_t *out_size);

/**
 * @brief 释放帧缓冲使用权
 *
 * 释放之前申请的帧缓冲访问权。
 *
 * @return 释放结果
 *   - EA_OK: 释放成功
 *   - EA_ERR_STATE: 未持有帧缓冲
 */
ea_err_t release_frame_buffer(void);

/**
 * @brief 请求模式切换
 *
 * 请求从当前模式切换到新模式。
 * 切换需要等待安全切换点（状态机处于 IDLE 或 DISPLAY 状态）。
 *
 * @param new_mode 目标模式
 * @param callback 切换完成回调，可为 NULL
 * @param user_data 回调用户数据
 *
 * @return 请求结果
 *   - MODE_SWITCH_GRANTED: 立即切换
 *   - MODE_SWITCH_DENIED: 切换被拒绝
 *   - MODE_SWITCH_PENDING: 等待安全切换点
 */
mode_switch_result_t request_mode_switch(app_mode_t new_mode,
                                          mode_switch_callback_t callback,
                                          void *user_data);

/**
 * @brief 进入临界区
 *
 * 进入临界区，禁用任务调度或获取全局锁。
 * 支持嵌套调用。
 *
 * @return 操作结果
 *   - EA_OK: 成功进入
 *   - EA_ERR_NOT_INITIALIZED: 模块未初始化
 *
 * @note 必须与 exit_critical_section() 配对使用
 */
ea_err_t enter_critical_section(void);

/**
 * @brief 退出临界区
 *
 * 退出临界区，恢复任务调度或释放全局锁。
 * 支持嵌套调用。
 *
 * @return 操作结果
 *   - EA_OK: 成功退出
 *   - EA_ERR_STATE: 未处于临界区
 */
ea_err_t exit_critical_section(void);

/**
 * @brief 检查是否处于临界区
 *
 * @return 是否处于临界区
 */
bool is_in_critical_section(void);

/**
 * @brief 获取当前运行模式
 *
 * @return 当前模式
 */
app_mode_t app_resource_get_mode(void);

/**
 * @brief 检查帧缓冲是否正在使用
 *
 * @return 是否正在使用
 */
bool is_frame_buffer_in_use(void);

/**
 * @brief 获取离线资源管理结构体
 *
 * 返回离线资源管理结构体指针，用于查询状态。
 *
 * @return 离线资源管理结构体指针，未初始化返回 NULL
 */
const offline_resource_t *app_resource_get_offline_resource(void);

/**
 * @brief 将模式转换为字符串
 *
 * @param mode 模式枚举值
 *
 * @return 模式对应的字符串描述
 */
const char *app_mode_to_str(app_mode_t mode);

/**
 * @brief 处理待处理的模式切换
 *
 * 在安全切换点调用，完成之前被延迟的模式切换。
 */
void process_pending_mode_switch(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_RESOURCE_H */
