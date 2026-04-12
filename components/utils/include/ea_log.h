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
 * 使用方法：直接传入 TAG 参数
 * 示例：
 *   static const char *TAG = "my_component";
 *   EA_LOGI(TAG, "Hello %s", "world");
 */
#define EA_LOGE(tag, format, ...) ESP_LOGE(tag, format, ##__VA_ARGS__)
#define EA_LOGW(tag, format, ...) ESP_LOGW(tag, format, ##__VA_ARGS__)
#define EA_LOGI(tag, format, ...) ESP_LOGI(tag, format, ##__VA_ARGS__)
#define EA_LOGD(tag, format, ...) ESP_LOGD(tag, format, ##__VA_ARGS__)
#define EA_LOGV(tag, format, ...) ESP_LOGV(tag, format, ##__VA_ARGS__)

/**
 * @brief 带错误码的日志宏
 *
 * 示例：
 *   ea_err_t err = some_function();
 *   if (err != EA_OK) {
 *       EA_LOGE_ERR(TAG, err, "Operation failed");
 *   }
 */
#define EA_LOGE_ERR(tag, err, format, ...) \
    ESP_LOGE(tag, format " (err=0x%" PRIX32 ")", ##__VA_ARGS__, (uint32_t)(err))

#endif
