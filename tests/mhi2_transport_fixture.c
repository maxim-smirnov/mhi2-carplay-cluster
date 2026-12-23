/* Host substitutes at the QNX syscall boundary; transport.c is unmodified. */
#include "mhi2/capture.h"
#include <assert.h>
struct _io_msg { uint16_t type, combine_len, mgrid, subtype; };
typedef struct { void *base; size_t len; } iov_t;
#define _IO_MSG 0x113
#define _NTO_TIMEOUT_SEND 1
#define _NTO_TIMEOUT_REPLY 2
#define SETIOV(i, p, n) ((i)->base = (void *)(p), (i)->len = (n))
static unsigned arms, cancels, sends, opens, closes, detaches, fail_arm;
static int open_error, send_error, close_error;
static bool armed;
static const uint8_t *expected_frame;
static size_t expected_length;
static int mock_timeout(clockid_t clock, int flags, const void *event,
                        const uint64_t *duration, uint64_t *old) {
    assert(clock == CLOCK_MONOTONIC && !event && !old);
    if (!flags) {
        assert(!duration);
        ++cancels;
        armed = false;
        return 3;
    }
    assert(flags == (_NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY));
    assert(duration && *duration == 500000000);
    if (++arms == fail_arm) { errno = EPERM; return -1; }
    armed = true;
    return 3; /* Success returns previous flags, which need not be zero. */
}
static int mock_open(const char *path, int flags) {
    assert(armed && !strcmp(path, "/dev/ipod0"));
    assert(flags == (O_RDONLY | O_NONBLOCK)); /* a directory node: EISDIR for writing */
    ++opens;
    errno = open_error;
    return open_error ? -1 : 27;
}
/* The driver's artwork store: a byte count, then as much as fits. */
static int32_t artwork_count;
static uint32_t artwork_capacity;
static int mock_artwork(const iov_t *iov, const iov_t *reply, int replies) {
    const uint16_t header[] = {0x113,20,0x13,0x2100};
    const uint32_t tail[] = {0,artwork_capacity,0};
    assert(iov[0].len == 20 && !memcmp(iov[0].base, header, 8));
    assert(!memcmp((uint8_t *)iov[0].base + 8, tail, 12));
    assert(replies == (artwork_capacity ? 2 : 1) && reply[0].len == 4);
    memcpy(reply[0].base, &artwork_count, 4);
    if (artwork_capacity) {
        assert(reply[1].len == artwork_capacity);
        memset(reply[1].base, 0x5A, artwork_capacity);
    }
    ++sends;
    errno = send_error;
    return send_error ? -1 : 0;
}
static int mock_send(int fd, const iov_t *iov, int count, const iov_t *reply, int replies) {
    assert(armed && fd == 27);
    if (count == 1) return mock_artwork(iov, reply, replies);
    assert(count == 2 && !reply && !replies);
    /* The raw client ABI is native endian, followed by the semantic frame. */
    const uint16_t header[] = {0x113,20,0x13,0x3000};
    const uint32_t tail[] = {0,(uint32_t)expected_length,0};
    assert(iov[0].len == 20 && !memcmp(iov[0].base, header, 8));
    assert(!memcmp((uint8_t *)iov[0].base + 8, tail, 12));
    assert(iov[1].len == expected_length &&
           !memcmp(iov[1].base, expected_frame, expected_length));
    ++sends;
    errno = send_error;
    return send_error ? -1 : 0;
}
static int mock_close(int fd) {
    assert(armed && fd == 27);
    ++closes;
    errno = close_error;
    return close_error ? -1 : 0;
}
static int mock_detach(int fd) {
    assert(fd == 27);
    ++detaches;
    return 0;
}
#define TimerTimeout mock_timeout
#define open mock_open
#define MsgSendv mock_send
#define close mock_close
#define ConnectDetach mock_detach
#include "../hook/mhi2/transport.c"

static void reset(void) {
    arms = cancels = sends = opens = closes = detaches = fail_arm = 0;
    open_error = send_error = close_error = 0;
    armed = false;
}
int main(void) {
    uint8_t start[24] = {0x40,0x40,0,24,0x52,0,0,6,0,0,0,16,
                        0,4,0,1,0,4,0,2,0,4,0,3};
    uint8_t stop[12] = {0x40,0x40,0,12,0x52,3,0,6,0,0,0,16};
    unsetenv("MHI2_IAP2_DEVICE");
    assert(mhi2_transport_send(start, sizeof(start)) == EINVAL && !arms);
    setenv("MHI2_IAP2_DEVICE", "/dev/ipod0", 1);
    assert(mhi2_transport_send(NULL, 24) == EINVAL && !arms);
    assert(mhi2_transport_send(start, 23) == EINVAL && !arms);
    start[4] = 0;
    assert(mhi2_transport_send(start, 24) == EINVAL && !arms);
    start[4] = 0x52;
    expected_frame = start; expected_length = sizeof(start);
    assert(mhi2_transport_send(start, sizeof(start)) == 0);
    assert(arms == 3 && cancels == 3 && sends == 1 && closes == 1 && !armed);
    reset();
    expected_frame = stop; expected_length = sizeof(stop);
    assert(mhi2_transport_send(stop, sizeof(stop)) == 0 && sends == 1);
    /* Destination sharing: start and stop carry no parameters, the reply varies. */
    uint8_t status[24] = {0x40,0x40,0,24,0x10,0xDD};
    uint8_t request[6] = {0x40,0x40,0,6,0x10,0xDA};
    reset();
    expected_frame = status; expected_length = sizeof(status);
    assert(mhi2_transport_send(status, sizeof(status)) == 0 && sends == 1);
    expected_frame = request; expected_length = sizeof(request);
    assert(mhi2_transport_send(request, sizeof(request)) == 0 && sends == 2);
    request[5] = 0xDD; /* a reply without parameters */
    assert(mhi2_transport_send(request, sizeof(request)) == EINVAL);
    request[5] = 0xDB; /* the phone's message, not ours */
    assert(mhi2_transport_send(request, sizeof(request)) == EINVAL && sends == 2);
    uint8_t vehicle[11] = {0x40,0x40,0,11,0xA1,1,0,5,0,6,1};
    expected_frame = vehicle; expected_length = sizeof(vehicle);
    assert(mhi2_transport_send(vehicle, sizeof(vehicle)) == 0 && sends == 3);
    vehicle[4] = vehicle[5] = 0xFF; /* 0xFFFF; 0xFFFB is ours */
    assert(mhi2_transport_send(vehicle, sizeof(vehicle)) == EINVAL);
    vehicle[5] = 0xFB;
    assert(mhi2_transport_send(vehicle, sizeof(vehicle)) == 0 && sends == 4);
    /* Calls: a command has one byte, swapping none. */
    const uint8_t commands[] = {0x5B, 0x5C, 0x5F, 0x60};
    for (size_t i = 0; i < sizeof(commands); ++i) {
        uint8_t command[11] = {0x40,0x40,0,11,0x41,commands[i],0,5,0,0,1};
        reset();
        expected_frame = command; expected_length = sizeof(command);
        assert(mhi2_transport_send(command, sizeof(command)) == 0 && sends == 1);
        command[3] = 6;
        assert(mhi2_transport_send(command, 6) == EINVAL && sends == 1);
    }
    uint8_t swap[6] = {0x40,0x40,0,6,0x41,0x5D};
    uint8_t calls[38] = {0x40,0x40,0,38,0x41,0x54};
    reset();
    expected_frame = swap; expected_length = sizeof(swap);
    assert(mhi2_transport_send(swap, sizeof(swap)) == 0 && sends == 1);
    swap[5] = 0x5A; /* InitiateCall is not ours */
    assert(mhi2_transport_send(swap, sizeof(swap)) == EINVAL);
    expected_frame = calls; expected_length = sizeof(calls);
    assert(mhi2_transport_send(calls, sizeof(calls)) == 0 && sends == 2);
    expected_frame = stop; expected_length = sizeof(stop);
    reset();
    open_error = ENOENT;
    assert(mhi2_transport_send(stop, sizeof(stop)) == ENOENT);
    assert(arms == 1 && cancels == 1 && !sends && !closes && !armed);
    reset();
    send_error = ETIMEDOUT;
    assert(mhi2_transport_send(stop, sizeof(stop)) == ETIMEDOUT);
    assert(closes == 1 && !armed);
    reset();
    close_error = EIO;
    assert(mhi2_transport_send(stop, sizeof(stop)) == EIO && !armed);
    for (unsigned failure = 1; failure <= 3; ++failure) {
        reset(); fail_arm = failure;
        assert(mhi2_transport_send(stop, sizeof(stop)) != 0);
        assert(!armed);
        if (failure == 1) assert(!opens && !sends && !closes);
        if (failure == 2) assert(opens == 1 && !sends && closes == 1);
        if (failure == 3) assert(sends == 1 && !closes && detaches == 1);
    }
    uint8_t artwork[16];
    uint32_t count = 7;
    reset();
    artwork_count = 48211;
    assert(!mhi2_transport_artwork(NULL, 0, &count) && count == 48211 && closes == 1 && !armed);
    artwork_capacity = sizeof(artwork);
    artwork_count = 9;
    assert(!mhi2_transport_artwork(artwork, sizeof(artwork), &count) && count == 9);
    assert(artwork[8] == 0x5A);
    artwork_count = 17; /* more than fits, or an error: not ours to use */
    assert(mhi2_transport_artwork(artwork, sizeof(artwork), &count) == EIO && count == 9);
    artwork_count = -1;
    assert(mhi2_transport_artwork(artwork, sizeof(artwork), &count) == EIO);
    send_error = EINVAL;
    assert(mhi2_transport_artwork(artwork, sizeof(artwork), &count) == EINVAL && !armed);
    assert(mhi2_transport_artwork(NULL, 16, &count) == EINVAL);
    unsetenv("MHI2_IAP2_DEVICE");
    assert(mhi2_transport_artwork(artwork, sizeof(artwork), &count) == EINVAL);
    return 0;
}
