/**
 * @file album_ota.h
 * @brief OTA 固件更新模块接口
 *
 * 本模块负责固件版本检查、下载和安装，与心跳模块完全独立。
 * 仅在线模式下工作，WiFi 连接成功后自动检查一次。
 *
 * 流程：
 *   1. WiFi 就绪后调用 album_ota_check_and_update()
 *   2. 向服务端查询是否有新固件
 *   3. 有新固件则下载写入备用 OTA 分区
 *   4. 下载过程中在电子纸上显示进度
 *   5. 下载完成后重启到新固件
 *   6. 新固件启动自检，自检通过调用 album_ota_confirm() 确认
 *   7. 自检失败则 bootloader 自动回滚到旧版本
 */

#ifndef ALBUM_OTA_H
#define ALBUM_OTA_H

#include <stdbool.h>
#include "ea_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 枚举定义 ==================== */

/**
 * @brief OTA 更新状态枚举
 */
typedef enum {
    ALBUM_OTA_IDLE = 0,       /**< 空闲：无更新进行 */
    ALBUM_OTA_CHECKING,       /**< 检查中：正在查询服务端版本 */
    ALBUM_OTA_UPDATING,      /**< 更新中：正在下载固件 */
    ALBUM_OTA_DOWNLOADING,    /**< 下载中：正在写入 OTA 分区 */
    ALBUM_OTA_DOWNLOAD_DONE,  /**< 下载完成：等待重启 */
    ALBUM_OTA_FAILED,         /**< 失败：更新出错 */
} album_ota_state_t;

/**
 * @brief OTA 固件检查结果
 */
typedef struct {
    bool need_update;              /**< 是否需要更新 */
    char latest_version[32];       /**< 最新版本号 */
    char firmware_url[256];        /**< 固件下载 URL */
    char release_notes[128];       /**< 更新说明（可选） */
} album_ota_info_t;

/**
 * @brief OTA 进度回调函数类型
 *
 * @param progress 下载进度百分比（0-100）
 * @param state 当前 OTA 状态
 * @param user_data 用户数据
 */
typedef void (*album_ota_progress_cb_t)(int progress, album_ota_state_t state, void *user_data);

/* ==================== 公开 API ==================== */

/**
 * @brief 注册 OTA 进度回调
 *
 * OTA 状态变化时调用此回调，可用于在屏幕上显示进度。
 *
 * @param callback 回调函数指针
 * @param user_data 传递给回调的用户数据
 *
 * @return 无
 */
void album_ota_register_progress_cb(album_ota_progress_cb_t callback, void *user_data);

/**
 * @brief 启动 OTA 检查任务
 *
 * 创建独立任务执行版本检查和固件更新。
 * 仅在线模式下调用，WiFi 连接成功后触发。
 *
 * @return 启动结果
 *   - EA_OK: 任务启动成功
 *   - EA_ERR_STATE: 已有更新任务在运行
 *   - EA_ERR_NO_MEM: 任务创建失败
 */
ea_err_t album_ota_start_check(void);

/**
 * @brief 获取当前 OTA 状态
 *
 * @return 当前 OTA 状态
 */
album_ota_state_t album_ota_get_state(void);

/**
 * @brief 获取当前下载进度
 *
 * @return 下载进度百分比（0-100），非下载状态返回 0
 */
int album_ota_get_progress(void);

/**
 * @brief 确认当前固件有效
 *
 * 新固件启动自检通过后调用，阻止 bootloader 回滚。
 * 如果不调用此函数，下次重启将自动回滚到旧版本。
 *
 * @return 操作结果
 *   - EA_OK: 确认成功
 *   - EA_ERR_INVALID: 当前分区不是待确认的 OTA 分区
 */
ea_err_t album_ota_confirm(void);

/**
 * @brief 检查当前是否处于 OTA 待确认状态
 *
 * @return 是否待确认
 *   - true: 当前固件是通过 OTA 更新的，需要调用 album_ota_confirm() 确认
 *   - false: 当前固件是出厂固件或已确认
 */
bool album_ota_is_pending_confirm(void);

#ifdef __cplusplus
}
#endif

#endif /* ALBUM_OTA_H */