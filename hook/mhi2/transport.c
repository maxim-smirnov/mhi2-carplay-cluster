/* The iap2 client's raw-message resource-manager request.
 * The client API sends this 20-byte header plus a complete semantic frame;
 * the daemon selects control session 0 and adds the link header/checksum.
 * Keep every potentially blocking IPC in capture's single sender worker.
 * A server can defer a QNX reply timeout, so this is not a hard deadline.
 * TimerTimeout() covers only the next blocking kernel call. open() makes
 * several (path resolution first, then the connect to the server), so the
 * timeout armed before it bounds only the resolution step. The server here is
 * mm-ipod's own resource manager; if it stalls, only this worker waits. */
#include "capture.h"
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <sys/uio.h>

typedef struct {
    struct _io_msg message;
    uint32_t reserved, length, unused;
} raw_request_t;
typedef char raw_request_size_check[sizeof(raw_request_t) == 20 ? 1 : -1];

static int arm_timeout(void) {
    uint64_t timeout = 500000000; /* Arms the next blocking send/reply. */
    return TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                        NULL, &timeout, NULL) == -1 ? -1 : 0;
}

static void cancel_timeout(void) {
    TimerTimeout(CLOCK_MONOTONIC, 0, NULL, NULL, NULL);
}

int mhi2_transport_send(const uint8_t *frame, size_t len) {
    const char *device = getenv("MHI2_IAP2_DEVICE");
    if (!device || strncmp(device, "/dev/ipod", 9) || !frame ||
        (len != 12 && len != 24) || frame[0] != 0x40 || frame[1] != 0x40 ||
        read_be16(frame + 2) != len ||
        read_be16(frame + 4) != (len == 24 ? 0x5200 : 0x5203))
        return EINVAL;
    if (arm_timeout()) return errno;
    int fd = open(device, O_RDWR | O_NONBLOCK);
    int error = errno;
    cancel_timeout();
    if (fd == -1) return error;

    raw_request_t request = {{_IO_MSG, sizeof(raw_request_t), 0x13, 0x3000}, 0,
                             (uint32_t)len, 0};
    iov_t iov[2];
    SETIOV(&iov[0], &request, sizeof(request));
    SETIOV(&iov[1], frame, len);
    error = arm_timeout() ? errno : 0;
    if (!error && MsgSendvs(fd, iov, 2, NULL, 0) == -1) error = errno;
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
