#include "ea_crc32.h"

#include <stddef.h>
#include <stdint.h>

#define EA_CRC32_POLY 0xEDB88320U

static uint32_t ea_crc32_update_internal(uint32_t crc, const uint8_t *p, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1U) ? ((crc >> 1) ^ EA_CRC32_POLY) : (crc >> 1);
        }
    }
    return crc;
}

uint32_t ea_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFU;
    crc = ea_crc32_update_internal(crc, p, len);
    return crc ^ 0xFFFFFFFFU;
}

uint32_t ea_crc32_update(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    return ea_crc32_update_internal(crc, p, len);
}
