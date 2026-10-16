/* Passive MHI2 iAP2 capture. No Cinemo, AirPlay or driver send API. */
#ifndef MHI2_CAPTURE_H
#define MHI2_CAPTURE_H

#include "../framework/common.h"

/* Borrowed, complete semantic frame: 40 40, BE16 length, BE16 message ID,
 * then TLVs. The caller keeps ownership; nothing retains this buffer. */
HOOK_EXPORT void carplay_on_iap2_msg(const uint8_t *payload, size_t len);

/* Internal lifecycle, also used by the host integration fixture. */
void mhi2_capture_log_init(void);
void mhi2_capture_shutdown(void);

#endif
