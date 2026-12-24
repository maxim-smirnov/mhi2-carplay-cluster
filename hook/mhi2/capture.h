/*
 * iAP2 capture inside the MHI2 mm-ipod (docs/build-and-deploy/BUILD_SYSTEM.md, Audi TT builds).
 *
 * - detour.c hands over each complete frame the driver receives and the Identify it builds.
 * - capture.c feeds route guidance, destination sharing, vehicle data and calls from them.
 * - cover.c fetches the artwork the driver has received for the song.
 * - subscription.c decides when to ask the phone for route guidance; transport.c sends.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_CAPTURE_H
#define MHI2_CAPTURE_H

#include "../framework/common.h"

/* Message ids that framework/iap2_protocol.h does not name. */
#define MHI2_MSG_AUTH_FAILED        0xAA04
#define MHI2_MSG_CALL_STATE         0x4155
#define MHI2_MSG_COMMUNICATIONS     0x4158
#define MHI2_MSG_ACCEPT_CALL        0x415B
#define MHI2_MSG_END_CALL           0x415C
#define MHI2_MSG_SWAP_CALLS         0x415D
#define MHI2_MSG_HOLD_STATUS        0x415F
#define MHI2_MSG_MUTE_STATUS        0x4160
#define MHI2_MSG_POWER              0xAE01
#define MHI2_MSG_START_VEHICLE      0xA100
#define MHI2_MSG_VEHICLE_STATUS     0xA101
#define MHI2_MSG_STOP_VEHICLE       0xA102

/* Borrowed, complete semantic frame: 40 40, BE16 length, BE16 message ID,
 * then TLVs. The caller keeps ownership; nothing retains this buffer. */
HOOK_EXPORT void carplay_on_iap2_msg(const uint8_t* payload, size_t len);

/* Without mm-ipod, for the wireless receiver (phone_link.c): the daemon has the link, and the
 * messages come and go through these. Return and errors of send as mhi2_transport_send. */
enum { MHI2_LINK_BEGIN = 0,     /* a new link; data is the Identify the phone accepted */
       MHI2_LINK_MESSAGE = 1,   /* one control message from the phone */
       MHI2_LINK_FILE = 2 };    /* one payload of a file transfer */
HOOK_EXPORT void mhi2_capture_link_enable(int (*send)(const uint8_t* frame, size_t len));
HOOK_EXPORT int mhi2_capture_link(unsigned kind, const uint8_t* data, size_t len);

/* Internal lifecycle, also used by the host integration fixture. */
void mhi2_capture_log_init(void);
void mhi2_capture_shutdown(void);
void mhi2_capture_enable_subscription(int (*send_frame)(const uint8_t*, size_t));
size_t mhi2_capture_identify(uint8_t* params, size_t len, size_t capacity);
void mhi2_capture_driver_frame(const uint8_t* data, size_t len, int authenticated);
int mhi2_transport_send(const uint8_t* frame, size_t len);
/* The artwork file of the current song: how many bytes the driver has, or, without a buffer,
 * how many the phone announced. */
int mhi2_transport_artwork(uint8_t* data, uint32_t capacity, uint32_t* count);

#endif /* MHI2_CAPTURE_H */
