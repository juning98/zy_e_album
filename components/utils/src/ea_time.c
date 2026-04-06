#include "ea_time.h"

#include <time.h>

#include "esp_log.h"

static uint64_t s_epoch_offset = 0;

void ea_time_set_epoch(uint64_t epoch_ms)
{
    s_epoch_offset = epoch_ms - (esp_log_timestamp() / 1000);
}

uint64_t ea_time_get_epoch_ms(void)
{
    if (s_epoch_offset > 0) {
        return esp_log_timestamp() + (s_epoch_offset * 1000);
    }

    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    }

    return 0;
}

bool ea_time_is_expired(uint32_t start_ms, uint32_t timeout_ms)
{
    return ea_time_elapsed_ms(start_ms) >= timeout_ms;
}

uint32_t ea_time_elapsed_ms(uint32_t start_ms)
{
    return ea_time_get_ms() - start_ms;
}
