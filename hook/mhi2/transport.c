/*
 * Requests to mm-ipod's own resource manager: send one frame, read the artwork.
 *
 * Both are the iap2 client library's requests, a 20-byte header each.
 * RAW_MESSAGE carries a complete semantic frame; the daemon selects control
 * session 0 and adds the link header/checksum. ARTWORK_READ answers with a
 * byte count and the bytes.
 * Keep every potentially blocking IPC on a worker, never the packet thread.
 * A server can defer a QNX reply timeout, so this is not a hard deadline.
 * TimerTimeout() covers only the next blocking kernel call. open() makes
 * several (path resolution first, then the connect to the server), so the
 * timeout armed before it bounds only the resolution step. The server here is
 * mm-ipod's own resource manager; if it stalls, only this worker waits.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "capture.h"
#include "../framework/iap2_protocol.h"

#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/uio.h>

typedef struct {
    struct _io_msg message;
    uint32_t reserved, length, unused;
} raw_request_t;
#define RAW_MESSAGE     0x3000
#define ARTWORK_READ    0x2100
typedef char raw_request_size_check[sizeof(raw_request_t) == 20 ? 1 : -1];

static int arm_timeout(void) {
    uint64_t timeout = 500000000; /* Arms the next blocking send/reply. */
    return TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                        NULL, &timeout, NULL) == -1 ? -1 : 0;
}

static void cancel_timeout(void) {
    TimerTimeout(CLOCK_MONOTONIC, 0, NULL, NULL, NULL);
}

/* Only the requests this library makes. */
static bool known_request(uint16_t id, size_t len) {
    switch (id) {
    case IAP2_MSG_ROUTE_GUIDANCE_START: return len == 24;
    case IAP2_MSG_ROUTE_GUIDANCE_STOP: return len == 12;
    case IAP2_MSG_DEST_INFO_START:
    case IAP2_MSG_DEST_INFO_STOP:
    case MHI2_MSG_SWAP_CALLS: return len == 6;
    case MHI2_MSG_ACCEPT_CALL:
    case MHI2_MSG_END_CALL:
    case MHI2_MSG_HOLD_STATUS:
    case MHI2_MSG_MUTE_STATUS: return len == 11;
    case IAP2_MSG_CALL_STATE_START: return len == 38;
    case IAP2_MSG_DEST_INFO_STATUS:
    case MHI2_MSG_VEHICLE_STATUS:
    case IAP2_MSG_LOCATION_INFO: return len > 6 && len <= 256;
    default: return false;
    }
}

/* One request to mm-ipod's node. */
static int exchange(const char* device, const iov_t* sent, int sent_parts,
                    const iov_t* reply, int reply_parts) {
    if (arm_timeout()) return errno;
    /* The node is a directory (it holds eap/), so an open for writing fails with
     * EISDIR. A message does not need write access. */
    int fd = open(device, O_RDONLY | O_NONBLOCK);
    int error = errno;
    cancel_timeout();
    if (fd == -1) return error;

    error = arm_timeout() ? errno : 0;
    if (!error && MsgSendv(fd, sent, sent_parts, reply, reply_parts) == -1) error = errno;
    cancel_timeout();
    /* A timed-out send is ambiguous; the caller retries idempotent start/stop
     * requests. No descriptor or opaque client handle survives a session. */
    if (!arm_timeout()) {
        if (close(fd) == -1 && !error) error = errno;
        cancel_timeout();
    } else {
        /* Release the connection if timeout setup prevents the normal close. */
        ConnectDetach(fd);
        if (!error) error = EIO;
    }
    return error;
}

static const char* iap2_device(void) {
    const char* device = getenv("MHI2_IAP2_DEVICE");
    return device && !strncmp(device, "/dev/ipod", 9) ? device : NULL;
}

int mhi2_transport_send(const uint8_t* frame, size_t len) {
    const char* device = iap2_device();
    if (!device || !frame || len < 6 || frame[0] != 0x40 || frame[1] != 0x40 ||
        read_be16(frame + 2) != len || !known_request(read_be16(frame + 4), len))
        return EINVAL;
    raw_request_t request = {{_IO_MSG, sizeof(raw_request_t), 0x13, RAW_MESSAGE}, 0,
                             (uint32_t)len, 0};
    iov_t iov[2];
    SETIOV(&iov[0], &request, sizeof(request));
    SETIOV(&iov[1], frame, len);
    return exchange(device, iov, 2, NULL, 0);
}

int mhi2_transport_artwork(uint8_t* data, uint32_t capacity, uint32_t* count) {
    const char* device = iap2_device();
    if (!device || !count || (capacity && !data)) return EINVAL;
    raw_request_t request = {{_IO_MSG, sizeof(raw_request_t), 0x13, ARTWORK_READ}, 0, capacity, 0};
    int32_t bytes = -1;
    iov_t sent, reply[2];
    SETIOV(&sent, &request, sizeof(request));
    SETIOV(&reply[0], &bytes, sizeof(bytes));
    SETIOV(&reply[1], data, capacity);
    int error = exchange(device, &sent, 1, reply, capacity ? 2 : 1);
    if (error) return error;
    if (bytes < 0 || (capacity && (uint32_t)bytes > capacity)) return EIO;
    *count = (uint32_t)bytes;
    return 0;
}
