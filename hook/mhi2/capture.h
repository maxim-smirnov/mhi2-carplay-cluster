/* MHI2 iAP2 capture, optional route-guidance subscription, destination sharing and vehicle data. */
#ifndef MHI2_CAPTURE_H
#define MHI2_CAPTURE_H

#include "../framework/common.h"

/* Borrowed, complete semantic frame: 40 40, BE16 length, BE16 message ID,
 * then TLVs. The caller keeps ownership; nothing retains this buffer. */
HOOK_EXPORT void carplay_on_iap2_msg(const uint8_t *payload, size_t len);

/* Internal lifecycle, also used by the host integration fixture. */
void mhi2_capture_log_init(void);
void mhi2_capture_shutdown(void);
void mhi2_capture_enable_subscription(int (*send_frame)(const uint8_t *, size_t));
size_t mhi2_capture_identify(uint8_t *params, size_t len, size_t capacity);
void mhi2_capture_driver_frame(const uint8_t *data, size_t len, int authenticated);
int mhi2_transport_send(const uint8_t *frame, size_t len);

#endif
