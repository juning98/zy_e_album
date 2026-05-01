/**
 * @file ea_err.h
 * @brief 统一错误码定义
 *
 * 本模块定义了项目统一的错误码类型和错误码值。
 * 所有组件的函数返回值都应使用 ea_err_t 类型。
 *
 * 错误码设计：
 *   - 0：成功 (EA_OK)
 *   - 1-999：通用错误
 *   - 0x1000-0x1FFF：SPI 相关错误
 *   - 0x2000-0x2FFF：显示相关错误
 *   - 0x3000-0x3FFF：网络相关错误
 *   - 0x4000-0x4FFF：存储相关错误
 *   - 0x5000-0x5FFF：配网相关错误
 *   - 0x6000-0x6FFF：应用相关错误
 *   - 0x7000-0x7FFF：SD 卡相关错误
 *   - 0x8000-0x8FFF：状态机相关错误
 *
 * 使用示例：
 * @code
 *   ea_err_t err = some_function();
 *   if (err != EA_OK) {
 *       ESP_LOGE(TAG, "Error: %s", ea_err_to_str(err));
 *   }
 * @endcode
 */

#ifndef EA_ERR_H
#define EA_ERR_H

#include <stdint.h>

/**
 * @brief 错误码类型定义
 *
 * 使用 uint32_t 作为底层类型，便于扩展和调试。
 */
typedef uint32_t ea_err_t;

/* ==================== 通用错误码 (0-999) ==================== */

#define EA_OK             ((ea_err_t)0)  /**< 操作成功 */
#define EA_ERR_GENERIC    ((ea_err_t)1)  /**< 通用错误，无具体分类 */
#define EA_ERR_NO_MEM     ((ea_err_t)2)  /**< 内存不足 */
#define EA_ERR_TIMEOUT    ((ea_err_t)3)  /**< 操作超时 */
#define EA_ERR_INVALID    ((ea_err_t)4)  /**< 参数无效 */
#define EA_ERR_NOT_FOUND  ((ea_err_t)5)  /**< 资源未找到 */
#define EA_ERR_BUSY       ((ea_err_t)6)  /**< 资源忙 */
#define EA_ERR_STATE      ((ea_err_t)7)  /**< 状态错误 */
#define EA_ERR_NOT_INITIALIZED ((ea_err_t)8)  /**< 未初始化 */
#define EA_ERR_NOT_SUPPORTED   ((ea_err_t)9)  /**< 不支持的操作 */
#define EA_ERR_INVALID_STATE   ((ea_err_t)10) /**< 状态无效 */

/* ==================== SPI 相关错误码 (0x1000-0x1FFF) ==================== */

#define EA_ERR_SPI_BASE        ((ea_err_t)0x1000)  /**< SPI 错误码基址 */
#define EA_ERR_SPI_LOCKED      (EA_ERR_SPI_BASE + 1)  /**< SPI 总线被锁定 */
#define EA_ERR_SPI_TIMEOUT     (EA_ERR_SPI_BASE + 2)  /**< SPI 操作超时 */
#define EA_ERR_SPI_INIT_FAILED (EA_ERR_SPI_BASE + 3)  /**< SPI 初始化失败 */

/* ==================== 显示相关错误码 (0x2000-0x2FFF) ==================== */

#define EA_ERR_DISPLAY_BASE    ((ea_err_t)0x2000)  /**< 显示错误码基址 */
#define EA_ERR_DISPLAY_INIT    (EA_ERR_DISPLAY_BASE + 1)  /**< 显示初始化失败 */
#define EA_ERR_DISPLAY_PARAM   (EA_ERR_DISPLAY_BASE + 2)  /**< 显示参数错误 */
#define EA_ERR_DISPLAY_HW      (EA_ERR_DISPLAY_BASE + 3)  /**< 显示硬件错误 */
#define EA_ERR_DISPLAY_BUSY    (EA_ERR_DISPLAY_BASE + 4)  /**< 显示忙 */
#define EA_ERR_DISP_IO_FAILED  (EA_ERR_DISPLAY_BASE + 5)  /**< 显示 I/O 失败 */

/* ==================== 网络相关错误码 (0x3000-0x3FFF) ==================== */

#define EA_ERR_NET_BASE        ((ea_err_t)0x3000)  /**< 网络错误码基址 */
#define EA_ERR_NET_LINK_DOWN   (EA_ERR_NET_BASE + 1)  /**< 网络链路断开 */
#define EA_ERR_NET_CONNECT     (EA_ERR_NET_BASE + 2)  /**< 网络连接失败 */
#define EA_ERR_NET_TIMEOUT     (EA_ERR_NET_BASE + 3)  /**< 网络超时 */
#define EA_ERR_NET_PARSE       (EA_ERR_NET_BASE + 4)  /**< 数据解析失败 */
#define EA_ERR_NET_NO_TASK     (EA_ERR_NET_BASE + 5)  /**< 无可用任务 */
#define EA_ERR_NET_SERVER      (EA_ERR_NET_BASE + 6)  /**< 服务器错误 */

/* ==================== 存储相关错误码 (0x4000-0x4FFF) ==================== */

#define EA_ERR_STORAGE_BASE    ((ea_err_t)0x4000)  /**< 存储错误码基址 */
#define EA_ERR_STORAGE_INIT    (EA_ERR_STORAGE_BASE + 1)  /**< 存储初始化失败 */
#define EA_ERR_STORAGE_READ    (EA_ERR_STORAGE_BASE + 2)  /**< 存储读取失败 */
#define EA_ERR_STORAGE_WRITE   (EA_ERR_STORAGE_BASE + 3)  /**< 存储写入失败 */

/* ==================== 配网相关错误码 (0x5000-0x5FFF) ==================== */

#define EA_ERR_PROV_BASE       ((ea_err_t)0x5000)  /**< 配网错误码基址 */
#define EA_ERR_PROV_WIFI       (EA_ERR_PROV_BASE + 1)  /**< WiFi 错误 */
#define EA_ERR_PROV_HTTP       (EA_ERR_PROV_BASE + 2)  /**< HTTP 错误 */

/* ==================== 应用相关错误码 (0x6000-0x6FFF) ==================== */

#define EA_ERR_APP_BASE        ((ea_err_t)0x6000)  /**< 应用错误码基址 */
#define EA_ERR_APP_INIT        (EA_ERR_APP_BASE + 1)  /**< 应用初始化失败 */

/* ==================== SD 卡相关错误码 (0x7000-0x7FFF) ==================== */

#define EA_ERR_SD_BASE         ((ea_err_t)0x7000)  /**< SD 卡错误码基址 */
#define EA_ERR_SD_INIT_FAILED  (EA_ERR_SD_BASE + 1)  /**< SD 卡初始化失败 */
#define EA_ERR_SD_MOUNT_FAILED (EA_ERR_SD_BASE + 2)  /**< SD 卡挂载失败 */
#define EA_ERR_SD_UNMOUNT_FAILED (EA_ERR_SD_BASE + 3)  /**< SD 卡卸载失败 */
#define EA_ERR_SD_NO_CARD      (EA_ERR_SD_BASE + 4)  /**< SD 卡未插入 */
#define EA_ERR_SD_CARD_REMOVED (EA_ERR_SD_BASE + 5)  /**< SD 卡已移除 */
#define EA_ERR_SD_READ_FAILED  (EA_ERR_SD_BASE + 6)  /**< SD 卡读取失败 */
#define EA_ERR_SD_WRITE_FAILED (EA_ERR_SD_BASE + 7)  /**< SD 卡写入失败 */
#define EA_ERR_SD_FILE_NOT_FOUND (EA_ERR_SD_BASE + 8)  /**< 文件未找到 */
#define EA_ERR_SD_DIR_NOT_FOUND  (EA_ERR_SD_BASE + 9)  /**< 目录未找到 */
#define EA_ERR_SD_NO_SPACE     (EA_ERR_SD_BASE + 10) /**< SD 卡空间不足 */
#define EA_ERR_SD_CRC_MISMATCH (EA_ERR_SD_BASE + 11) /**< CRC 校验失败 */
#define EA_ERR_SD_PARAM_INVALID (EA_ERR_SD_BASE + 12) /**< 参数无效 */

/* ==================== 状态机相关错误码 (0x8000-0x8FFF) ==================== */

#define EA_ERR_OFSM_BASE       ((ea_err_t)0x8000)  /**< 状态机错误码基址 */
#define EA_ERR_OFSM_INIT_FAILED (EA_ERR_OFSM_BASE + 1)  /**< 状态机初始化失败 */
#define EA_ERR_OFSM_DEINIT_FAILED (EA_ERR_OFSM_BASE + 2)  /**< 状态机反初始化失败 */
#define EA_ERR_OFSM_STATE_INVALID (EA_ERR_OFSM_BASE + 3)  /**< 无效状态 */
#define EA_ERR_OFSM_EVENT_INVALID (EA_ERR_OFSM_BASE + 4)  /**< 无效事件 */
#define EA_ERR_OFSM_TRANSITION_FAILED (EA_ERR_OFSM_BASE + 5)  /**< 状态转换失败 */
#define EA_ERR_OFSM_NO_HANDLER (EA_ERR_OFSM_BASE + 6)  /**< 未注册事件处理器 */
#define EA_ERR_OFSM_QUEUE_FULL (EA_ERR_OFSM_BASE + 7)  /**< 事件队列已满 */
#define EA_ERR_OFSM_QUEUE_EMPTY (EA_ERR_OFSM_BASE + 8)  /**< 事件队列已空 */
#define EA_ERR_OFSM_TIMEOUT    (EA_ERR_OFSM_BASE + 9)  /**< 状态机操作超时 */
#define EA_ERR_OFSM_BUSY       (EA_ERR_OFSM_BASE + 10) /**< 状态机忙 */
#define EA_ERR_OFSM_NOT_INITIALIZED (EA_ERR_OFSM_BASE + 11) /**< 状态机未初始化 */
#define EA_ERR_OFSM_ALREADY_INITIALIZED (EA_ERR_OFSM_BASE + 12) /**< 状态机已初始化 */

/**
 * @brief 将错误码转换为可读字符串
 *
 * @param err 错误码
 *
 * @return 错误码对应的字符串描述
 *
 * 使用示例：
 * @code
 *   ESP_LOGE(TAG, "Error: %s", ea_err_to_str(err));
 * @endcode
 */
const char *ea_err_to_str(ea_err_t err);

#endif
