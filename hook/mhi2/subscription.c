/*
 * Route-guidance subscription - see subscription.h.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "subscription.h"

#include "capture.h"
#include "../routeguidance/rgd_tlv.h"
#include "../framework/iap2_protocol.h"

#define IDENT_LIST_SENT     6
#define IDENT_LIST_RECV     7

/* ---------------- pure helpers ---------------- */

static void reset(mhi2_subscription_t* s, bool authenticated, bool rejected) {
    uint64_t generation = s->generation + 1;
    memset(s, 0, sizeof(*s));
    s->generation = generation;
    s->authenticated = authenticated;
    s->rejected = rejected;
}

static bool valid_params(const uint8_t* p, size_t len) {
    for (size_t off = 0; off < len;) {
        if (len - off < 4) return false;
        size_t n = read_be16(p + off);
        if (n < 4 || n > len - off) return false;
        off += n;
    }
    return true;
}

static bool has_id(const uint8_t* p, size_t len, uint16_t id) {
    for (size_t off = 0; off + 2 <= len; off += 2)
        if (read_be16(p + off) == id) return true;
    return false;
}

/* ---------------- Identify ---------------- */

size_t mhi2_subscription_identify(mhi2_subscription_t* s, uint8_t* p,
                                 size_t len, size_t capacity) {
    /* Each regenerated Identify invalidates acceptance of the previous one. */
    reset(s, s->authenticated, s->rejected);
    if (s->rejected || !p || len > capacity || capacity > UINT16_MAX - 6 ||
        !valid_params(p, len)) return len;
    bool sent = false, received = false;
    uint16_t component = 0;
    for (size_t off = 0; off < len;) {
        size_t n = read_be16(p + off);
        uint16_t id = read_be16(p + off + 2);
        const uint8_t* value = p + off + 4;
        size_t bytes = n - 4;
        if (id == IDENT_LIST_SENT) {
            if (sent || bytes % 2 || !has_id(value, bytes, IAP2_MSG_ROUTE_GUIDANCE_START) ||
                !has_id(value, bytes, IAP2_MSG_ROUTE_GUIDANCE_STOP)) return len;
            sent = true;
        } else if (id == IDENT_LIST_RECV) {
            if (received || bytes % 2 || !has_id(value, bytes, IAP2_MSG_ROUTE_GUIDANCE_UPDATE) ||
                !has_id(value, bytes, IAP2_MSG_ROUTE_GUIDANCE_MANEUVER) ||
                !has_id(value, bytes, IAP2_MSG_ROUTE_GUIDANCE_LANE)) return len;
            received = true;
        } else if (id == IDENT_TLV_ROUTE_GUIDANCE_COMPONENT) {
            if (component || !valid_params(value, bytes)) return len;
            for (size_t inner = 0; inner < bytes; inner += read_be16(value + inner)) {
                if (read_be16(value + inner + 2) != RGD_COMP_COMPONENT_ID) continue;
                if (component || read_be16(value + inner) != 6) return len;
                component = read_be16(value + inner + 4);
                if (!component) return len;
            }
            if (!component) return len;
        }
        off += n;
    }
    if (!sent || !received) return len;
    if (!component) {
        /* Avoid identifiers already used by any nested component declaration. */
        for (component = 0x10; component != 0; ++component) {
            bool collision = false;
            for (size_t off = 0; off < len; off += read_be16(p + off)) {
                size_t n = read_be16(p + off);
                if (n >= 10 && valid_params(p + off + 4, n - 4) &&
                    rgd_extract_component_id(p + off, n) == component)
                    collision = true;
            }
            if (!collision) break;
        }
        if (!component) return len;
        size_t added = rgd_build_component_tlv(p + len, capacity - len, component);
        if (!added) return len;
        len += added;
    }
    s->component = component;
    s->prepared = true;
    return len;
}

/* ---------------- session ---------------- */

void mhi2_subscription_observe(mhi2_subscription_t* s, uint16_t id, int auth) {
    switch (id) {
    case IAP2_MSG_AUTH_REQ_CERT:
        reset(s, false, false);
        break;
    case IAP2_MSG_IDENTIFY_START:
        reset(s, auth >= 0 ? auth != 0 : s->authenticated, false);
        break;
    case IAP2_MSG_IDENTIFY_END: /* 0x1D03 is rejection, not acceptance. */
        reset(s, s->authenticated, true);
        break;
    case MHI2_MSG_AUTH_FAILED:
        reset(s, false, true);
        break;
    case IAP2_MSG_AUTH_COMPLETE:
        s->authenticated = true;
        break;
    case IAP2_MSG_IDENTIFY_ACCEPTED:
        s->accepted = s->prepared && !s->rejected;
        break;
    case IAP2_MSG_ROUTE_GUIDANCE_UPDATE:
    case IAP2_MSG_ROUTE_GUIDANCE_MANEUVER:
    case IAP2_MSG_ROUTE_GUIDANCE_LANE:
        if (s->prepared && s->accepted && s->authenticated)
            s->active = s->response = true;
        break;
    default:
        break;
    }
}

size_t mhi2_subscription_next(mhi2_subscription_t* s, bool enabled, uint64_t now,
                             uint8_t frame[24]) {
    if (!s->prepared || !s->accepted || !s->authenticated || s->rejected) return 0;
    uint16_t id;
    if (!enabled && s->active) id = IAP2_MSG_ROUTE_GUIDANCE_STOP;
    else if (enabled && !s->response && now >= s->retry_at) id = IAP2_MSG_ROUTE_GUIDANCE_START;
    else return 0;
    size_t n = 6;
    n += iap2_build_tlv_u16(frame + n, 24 - n, 0, s->component);
    if (id == IAP2_MSG_ROUTE_GUIDANCE_START)
        for (uint16_t key = 1; key <= 3; ++key)
            n += iap2_build_tlv(frame + n, 24 - n, key, NULL, 0);
    frame[0] = frame[1] = 0x40;
    write_be16(frame + 2, (uint16_t)n);
    write_be16(frame + 4, id);
    return n;
}

void mhi2_subscription_complete(mhi2_subscription_t* s, uint64_t generation,
                                uint16_t id, bool success, uint64_t now) {
    if (generation != s->generation) return;
    if (!success) { s->retry_at = now + 1000; return; }
    if (id == IAP2_MSG_ROUTE_GUIDANCE_STOP) {
        s->active = s->response = false;
        s->attempts = 0;
        s->retry_at = 0;
    } else {
        s->active = true;
        if (s->attempts < 5) ++s->attempts;
        s->retry_at = now + (s->attempts < 5 ? 2000 : 10000);
    }
}
