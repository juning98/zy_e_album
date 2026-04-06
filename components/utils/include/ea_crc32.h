#ifndef EA_CRC32_H
#define EA_CRC32_H

#include <stdint.h>
#include <stddef.h>

uint32_t ea_crc32(const void *data, size_t len);

uint32_t ea_crc32_update(uint32_t crc, const void *data, size_t len);

#endif
