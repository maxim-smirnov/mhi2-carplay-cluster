/* One phone session through the real capture, dest_hook.c and bus: Identify, the start
 * request, a shared destination, its status reply. Prints each frame sent to the phone. */
#include "mhi2/capture.h"
#include "framework/iap2_protocol.h"
#include <assert.h>

static pthread_mutex_t sent_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t sent[8][256];
static size_t sent_len[8];
static unsigned sent_count, fail_next;
static pthread_t packet_thread;

static int sender(const uint8_t *frame, size_t len) {
    assert(!pthread_equal(pthread_self(), packet_thread)); /* never on the driver's thread */
    pthread_mutex_lock(&sent_lock);
    int result = fail_next ? (--fail_next, EAGAIN) : 0;
    if (!result) {
        assert(sent_count < 8 && len <= 256);
        memcpy(sent[sent_count], frame, len);
        sent_len[sent_count++] = len;
    }
    pthread_mutex_unlock(&sent_lock);
    return result;
}

static unsigned count(void) {
    pthread_mutex_lock(&sent_lock);
    unsigned n = sent_count;
    pthread_mutex_unlock(&sent_lock);
    return n;
}

static void await(unsigned n) {
    for (int i = 0; i < 500 && count() < n; ++i) usleep(10000);
    assert(count() == n);
}

static void incoming(uint16_t id, const uint8_t *body, size_t len) {
    uint8_t frame[512] = {0x40, 0x40};
    write_be16(frame + 2, (uint16_t)(len + 6));
    write_be16(frame + 4, id);
    if (len) memcpy(frame + 6, body, len);
    mhi2_capture_driver_frame(frame, len + 6, -1);
}

static const uint8_t offer[] = {0,10,0,6,0x10,0xDA,0x10,0xDC,0x10,0xDD, 0,6,0,7,0x10,0xDB};

static size_t identify(uint8_t *p, size_t capacity) {
    memcpy(p, offer, sizeof(offer));
    return mhi2_capture_identify(p, sizeof(offer), capacity);
}

int main(void) {
    uint8_t p[512];
    iap2_tlv_t vehicle, name;
    packet_thread = pthread_self();
    mhi2_capture_log_init();
    mhi2_capture_enable_subscription(sender);

    /* No room, or message IDs missing: the driver's bytes stay as they are. */
    incoming(0x1D00, NULL, 0);
    assert(identify(p, sizeof(offer) + 4) == sizeof(offer) && !memcmp(p, offer, sizeof(offer)));
    memcpy(p, offer, sizeof(offer));
    p[9] = 0xDE;
    assert(mhi2_capture_identify(p, sizeof(offer), sizeof(p)) == sizeof(offer));
    incoming(0xAA05, NULL, 0);
    incoming(0x1D02, NULL, 0);
    usleep(2500000);
    assert(!count()); /* nothing offered, nothing requested */

    /* Authentication first, as on the unit; the first send fails and is retried. */
    incoming(0xAA00, NULL, 0);
    incoming(0xAA05, NULL, 0);
    incoming(0x1D00, NULL, 0);
    size_t n = identify(p, sizeof(p));
    assert(n > sizeof(offer) && !memcmp(p, offer, sizeof(offer)));
    assert(iap2_find_tlv(p, n, 20, &vehicle));
    assert(iap2_find_tlv(vehicle.value, vehicle.value_len, 8, &name));
    assert(name.value_len == 5 && !memcmp(name.value, "Audi", 5));
    fail_next = 1;
    incoming(0x1D02, NULL, 0);
    await(1);
    assert(sent_len[0] == 6 && read_be16(sent[0] + 4) == 0x10DA);

    uint8_t place[128];
    size_t len = 0;
    const uint8_t latitude[] = {0x0D,0x20,0,0}, longitude[] = {0x03,0x58,0,0}; /* 52.5, 13.375 */
    uint8_t point[16];
    size_t point_len = iap2_build_tlv(point, sizeof(point), 0, latitude, 4);
    point_len += iap2_build_tlv(point + point_len, sizeof(point) - point_len, 1, longitude, 4);
    len += iap2_build_tlv_str(place + len, sizeof(place) - len, 0, "UID-1");
    len += iap2_build_tlv_str(place + len, sizeof(place) - len, 1, "Potsdamer Platz");
    len += iap2_build_tlv(place + len, sizeof(place) - len, 2, point, point_len);
    incoming(0x10DB, place, len);
    await(2);
    const uint8_t status[] = {0x40,0x40,0,24,0x10,0xDD, 0,10,0,0,'U','I','D','-','1',0,
                              0,8,0,2,0,4,0,2};
    assert(sent_len[1] == sizeof(status) && !memcmp(sent[1], status, sizeof(status)));

    /* A rejected Identify takes the offer back until the phone starts over. */
    incoming(0x1D03, NULL, 0);
    assert(identify(p, sizeof(p)) == sizeof(offer));
    incoming(0x1D02, NULL, 0);
    incoming(0x1D00, NULL, 0);
    assert(identify(p, sizeof(p)) > sizeof(offer));
    incoming(0x1D02, NULL, 0);
    await(3);
    assert(read_be16(sent[2] + 4) == 0x10DA);
    puts("done");
    fflush(stdout);
    getchar(); /* the test has read the bus */
    mhi2_capture_shutdown();
    return 0;
}
