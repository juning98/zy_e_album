#ifndef EA_LOG_H
#define EA_LOG_H

#include "esp_log.h"

#define EA_LOG_LEVEL_NONE    0
#define EA_LOG_LEVEL_ERROR   1
#define EA_LOG_LEVEL_WARN    2
#define EA_LOG_LEVEL_INFO    3
#define EA_LOG_LEVEL_DEBUG   4
#define EA_LOG_LEVEL_VERBOSE 5

#ifndef EA_LOG_LEVEL
#define EA_LOG_LEVEL EA_LOG_LEVEL_INFO
#endif

/**
 * @brief 简化日志宏，使用方式类似 ESP_LOG
 *
 * 使用方法：在每个 .c 文件中定义 TAG，然后直接使用
 * 示例：
 *   static const char *TAG = "my_component";
 *   EA_LOGI("Hello %s", "world");
 */
#define EA_LOGE(format, ...) ESP_LOGE(TAG, format, ##__VA_ARGS__)
#define EA_LOGW(format, ...) ESP_LOGW(TAG, format, ##__VA_ARGS__)
#define EA_LOGI(format, ...) ESP_LOGI(TAG, format, ##__VA_ARGS__)
#define EA_LOGD(format, ...) ESP_LOGD(TAG, format, ##__VA_ARGS__)
#define EA_LOGV(format, ...) ESP_LOGV(TAG, format, ##__VA_ARGS__)

/**
 * @brief 带错误码的日志宏
 *
 * 示例：
 *   ea_err_t err = some_function();
 *   if (err != EA_OK) {
 *       EA_LOGI_ERR(err, "Operation failed");
 *   }
 */
#define EA_LOGE_ERR(err, format, ...) \
    ESP_LOGE(TAG, format " (err=0x%" PRIX32 ")", ##__VA_ARGS__, (uint32_t)(err))

#endif
