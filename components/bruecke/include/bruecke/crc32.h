#pragma once
#include <stddef.h>
#include <stdint.h>
/* CRC-32 (IEEE 802.3, the zlib/java.util.zip one): crc = br_crc32(crc, data, n), start with 0. */
uint32_t br_crc32(uint32_t crc, const uint8_t *data, size_t n);
