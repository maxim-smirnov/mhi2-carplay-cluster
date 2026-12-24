/*
 * Cover art of the MHI2 capture: fetches the artwork the iAP2 driver has received and hands it
 * to coverart_hook.c.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_COVER_H
#define MHI2_COVER_H

#include "../framework/common.h"

/* Switched on by MHI2_COVER_ART=1. */
bool mhi2_cover_on(void);
/* reader: mhi2_transport_artwork, or a test's. */
void mhi2_cover_enable(int (*reader)(uint8_t* data, uint32_t capacity, uint32_t* count));
/* On the packet thread: does this NowPlayingUpdate describe a song? Most only carry the
 * play position. */
bool mhi2_cover_wants(const uint8_t* frame, size_t len);
/* On the frame worker. */
void mhi2_cover_message(const uint8_t* frame, size_t len);
/* Over Wi-Fi the file itself arrives, in the payloads of a file transfer. */
void mhi2_cover_file(const uint8_t* data, size_t len);
void mhi2_cover_reset(void);
void mhi2_cover_stop(void);

#endif /* MHI2_COVER_H */
