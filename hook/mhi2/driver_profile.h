/* Supported TT iAP2 driver code layout. Reject other layouts before patching. */
#ifndef MHI2_DRIVER_PROFILE_H
#define MHI2_DRIVER_PROFILE_H
#include <stdint.h>
#include <stddef.h>

#define MHI2_ENTRY_VA       0x12e00u
#define MHI2_TEXT_VA        0x04d54u
#define MHI2_TEXT_SIZE      0x1d32cu
#define MHI2_TEXT_CRC32     0xb53c3c17u
#define MHI2_CAPTURE_VA     0x1340cu
#define MHI2_RESUME_VA      0x13414u
#define MHI2_IDENT_TABLE_VA 0xa9c40u
#define MHI2_IDENT_LAST_VA  0x0abf8u

static inline uint32_t mhi2_crc32(const uint8_t *p, size_t n) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
#endif
