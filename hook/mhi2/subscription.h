/*
 * Route-guidance subscription of the MHI2 capture: when to send StartRouteGuidance 0x5200 and
 * StopRouteGuidance 0x5203. No I/O and no locks; the caller owns both.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_SUBSCRIPTION_H
#define MHI2_SUBSCRIPTION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Owned by capture's mutex. No driver pointers or borrowed buffers survive. */
typedef struct {
    uint64_t generation, retry_at;
    uint16_t component;
    unsigned attempts;
    bool authenticated, prepared, accepted, rejected, active, response;
} mhi2_subscription_t;

/* Append to the parameter list before the driver writes its semantic header.
 * Failure leaves the bytes unchanged and disables subscription for this Identify. */
size_t mhi2_subscription_identify(mhi2_subscription_t* s, uint8_t* params,
                                 size_t len, size_t capacity);
/* auth_snapshot is the driver's current auth bit, or -1 for a semantic-only caller. */
void mhi2_subscription_observe(mhi2_subscription_t* s, uint16_t id, int auth_snapshot);
size_t mhi2_subscription_next(mhi2_subscription_t* s, bool enabled, uint64_t now,
                             uint8_t frame[24]);
void mhi2_subscription_complete(mhi2_subscription_t* s, uint64_t generation,
                                uint16_t id, bool success, uint64_t now);

#endif /* MHI2_SUBSCRIPTION_H */
