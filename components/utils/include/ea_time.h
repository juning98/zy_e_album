#ifndef EA_TIME_H
#define EA_TIME_H

#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static inline uint32_t ea_time_get_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static inline void ea_time_delay_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

uint64_t ea_time_get_epoch_ms(void);

void ea_time_set_epoch(uint64_t epoch_ms);

bool ea_time_is_expired(uint32_t start_ms, uint32_t timeout_ms);

uint32_t ea_time_elapsed_ms(uint32_t start_ms);

#endif
