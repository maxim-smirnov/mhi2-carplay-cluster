/*
 * Code layout of the supported iAP2 driver (ipod-drvr-iap2.so, MU1339). detour.c compares the
 * text checksum first and leaves any other driver alone.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_DRIVER_PROFILE_H
#define MHI2_DRIVER_PROFILE_H

#include <stddef.h>
#include <stdint.h>

#define MHI2_ENTRY_VA       0x12e00u
#define MHI2_TEXT_VA        0x04d54u
#define MHI2_TEXT_SIZE      0x1d32cu
#define MHI2_TEXT_CRC32     0xb53c3c17u
/* link_handle_reply answers EINVAL (mov r0, #22) for a message id that is not in the
 * driver's own table, such as route guidance 0x52xx and destination 0x10DB. The caller
 * then leaves before MHI2_CAPTURE_VA and never returns the packet to the receive pool,
 * so a few such messages stop all input. With 0 the message goes on to the capture
 * point and the stock switch ignores it and recycles the packet. */
#define MHI2_UNKNOWN_ID_VA  0x11b04u
#define MHI2_UNKNOWN_ID_OLD 0xe3a00016u /* mov r0, #22 */
#define MHI2_UNKNOWN_ID_NEW 0xe3a00000u /* mov r0, #0 */
#define MHI2_CAPTURE_VA     0x1340cu
#define MHI2_RESUME_VA      0x13414u
/* bl nowplay_update_recv(instance, payload, len): the driver's handling of a NowPlayingUpdate. */
#define MHI2_NOWPLAY_CALL_VA 0x13708u
#define MHI2_NOWPLAY_VA     0x1bb18u
#define MHI2_IDENT_TABLE_VA 0xa9c40u
#define MHI2_IDENT_LAST_VA  0x0abf8u

static inline uint32_t mhi2_crc32(const uint8_t* p, size_t n) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

#endif /* MHI2_DRIVER_PROFILE_H */
