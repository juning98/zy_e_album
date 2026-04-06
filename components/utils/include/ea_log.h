#ifndef EA_LOG_H
#define EA_LOG_H

#include <stdarg.h>
#include <stdio.h>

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

#define EA_LOG_IMPL(tag, level, err, format, ...) do { \
    if (level <= EA_LOG_LEVEL) { \
        if ((err) != 0) { \
            ESP_LOGE(tag, format " (err=0x%" PRIX32 ")", ##__VA_ARGS__, (uint32_t)(err)); \
        } else { \
            ESP_LOG_LEVEL((esp_log_level_t)level, tag, format, ##__VA_ARGS__); \
        } \
    } \
} while (0)

#define EA_LOGE(tag, err, format, ...) EA_LOG_IMPL(tag, ESP_LOG_ERROR, err, format, ##__VA_ARGS__)
#define EA_LOGW(tag, err, format, ...) EA_LOG_IMPL(tag, ESP_LOG_WARN, err, format, ##__VA_ARGS__)
#define EA_LOGI(tag, err, format, ...) EA_LOG_IMPL(tag, ESP_LOG_INFO, err, format, ##__VA_ARGS__)
#define EA_LOGD(tag, err, format, ...) EA_LOG_IMPL(tag, ESP_LOG_DEBUG, err, format, ##__VA_ARGS__)
#define EA_LOGV(tag, err, format, ...) EA_LOG_IMPL(tag, ESP_LOG_VERBOSE, err, format, ##__VA_ARGS__)

#endif
