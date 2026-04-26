/**
 * @file ea_log.h
 * @brief 统一日志接口
 *
 * 本模块封装 ESP-IDF 的日志接口，提供统一的项目级日志宏。
 *
 * 日志级别：
 *   - NONE (0)：关闭所有日志
 *   - ERROR (1)：仅错误日志
 *   - WARN (2)：警告及以上日志
 *   - INFO (3)：信息及以上日志（默认）
 *   - DEBUG (4)：调试及以上日志
 *   - VERBOSE (5)：所有日志
 *
 * 使用示例：
 * @code
 *   static const char *TAG = "my_module";
 *
 *   EA_LOGI(TAG, "System started, version=%s", "1.0.0");
 *   EA_LOGW(TAG, "Retry count: %d", retry_count);
 *   EA_LOGE(TAG, "Failed to initialize: %d", err);
 *
 *   // 带错误码的日志
 *   EA_LOGE_ERR(TAG, err, "Operation failed");
 *   // 输出：Operation failed (err=0x3002)
 * @endcode
 */

#ifndef EA_LOG_H
#define EA_LOG_H

#include "esp_log.h"

/* ==================== 日志级别定义 ==================== */

#define EA_LOG_LEVEL_NONE    0   /**< 关闭所有日志 */
#define EA_LOG_LEVEL_ERROR   1   /**< 错误级别 */
#define EA_LOG_LEVEL_WARN    2   /**< 警告级别 */
#define EA_LOG_LEVEL_INFO    3   /**< 信息级别（默认） */
#define EA_LOG_LEVEL_DEBUG   4   /**< 调试级别 */
#define EA_LOG_LEVEL_VERBOSE 5   /**< 详细级别 */

/**
 * @brief 默认日志级别
 *
 * 可通过 Kconfig 配置 EA_LOG_LEVEL 修改。
 * 默认为 INFO 级别。
 */
#ifndef EA_LOG_LEVEL
#define EA_LOG_LEVEL EA_LOG_LEVEL_INFO
#endif

/* ==================== 日志宏定义 ==================== */

/**
 * @brief 错误日志宏
 *
 * 用于记录错误信息，表明程序遇到了严重问题。
 *
 * @param tag 模块标签
 * @param format 格式字符串
 * @param ... 可变参数
 */
#define EA_LOGE(tag, format, ...) ESP_LOGE(tag, format, ##__VA_ARGS__)

/**
 * @brief 警告日志宏
 *
 * 用于记录警告信息，表明可能存在问题但不影响运行。
 *
 * @param tag 模块标签
 * @param format 格式字符串
 * @param ... 可变参数
 */
#define EA_LOGW(tag, format, ...) ESP_LOGW(tag, format, ##__VA_ARGS__)

/**
 * @brief 信息日志宏
 *
 * 用于记录一般运行信息，如启动、状态变化等。
 *
 * @param tag 模块标签
 * @param format 格式字符串
 * @param ... 可变参数
 */
#define EA_LOGI(tag, format, ...) ESP_LOGI(tag, format, ##__VA_ARGS__)

/**
 * @brief 调试日志宏
 *
 * 用于记录调试信息，仅在开发阶段启用。
 *
 * @param tag 模块标签
 * @param format 格式字符串
 * @param ... 可变参数
 */
#define EA_LOGD(tag, format, ...) ESP_LOGD(tag, format, ##__VA_ARGS__)

/**
 * @brief 详细日志宏
 *
 * 用于记录最详细的信息，通常用于追踪执行流程。
 *
 * @param tag 模块标签
 * @param format 格式字符串
 * @param ... 可变参数
 */
#define EA_LOGV(tag, format, ...) ESP_LOGV(tag, format, ##__VA_ARGS__)

/**
 * @brief 带错误码的错误日志宏
 *
 * 在错误信息后附加错误码的十六进制表示。
 *
 * @param tag 模块标签
 * @param err 错误码 (ea_err_t)
 * @param format 格式字符串
 * @param ... 可变参数
 *
 * 使用示例：
 * @code
 *   ea_err_t err = device_init();
 *   if (err != EA_OK) {
 *       EA_LOGE_ERR(TAG, err, "Device init failed");
 *       // 输出：Device init failed (err=0x2001)
 *   }
 * @endcode
 */
#define EA_LOGE_ERR(tag, err, format, ...) \
    ESP_LOGE(tag, format " (err=0x%" PRIX32 ")", ##__VA_ARGS__, (uint32_t)(err))

#endif
