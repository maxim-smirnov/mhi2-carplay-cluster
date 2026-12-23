/* One phone session through the real capture, vehicle_hook.c and bus: Identify, the phone's
 * requests, values from the bus, a failed and a slow send, a rejected Identify. */
#include "mhi2/capture.h"
#include "framework/iap2_protocol.h"
#include <assert.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t status[64], speed[256];
static size_t status_len;
static unsigned statuses, speeds, fail_status, slow_speed;
static pthread_t packet_thread, send_thread;
static bool have_thread;

static int sender(const uint8_t *frame, size_t len) {
    uint16_t id = read_be16(frame + 4);
    assert(!pthread_equal(pthread_self(), packet_thread));
    pthread_mutex_lock(&lock);
    if (!have_thread) { send_thread = pthread_self(); have_thread = true; }
    assert(pthread_equal(pthread_self(), send_thread)); /* never the bus or frame thread */
    assert(frame[0] == 0x40 && frame[1] == 0x40 && read_be16(frame + 2) == len);
    int result = 0;
    unsigned wait = 0;
    if (id == 0xA101) {
        if (fail_status) { --fail_status; result = EAGAIN; }
        else {
            assert(len <= sizeof(status));
            memcpy(status, frame, len);
            status_len = len;
            ++statuses;
        }
    } else {
        assert(id == 0xFFFB && len <= sizeof(speed));
        memset(speed, 0, sizeof(speed));
        memcpy(speed, frame, len);
        ++speeds;
        if (slow_speed) { wait = 1500000; slow_speed = 0; }
    }
    pthread_mutex_unlock(&lock);
    if (wait) usleep(wait);
    return result;
}

static unsigned get(const unsigned *value) {
    pthread_mutex_lock(&lock);
    unsigned n = *value;
    pthread_mutex_unlock(&lock);
    return n;
}
static void await(const unsigned *value, unsigned n) {
    for (int i = 0; i < 1000 && get(value) < n; ++i) usleep(10000);
    assert(get(value) >= n);
}

static void incoming(uint16_t id, const uint8_t *body, size_t len) {
    uint8_t frame[128] = {0x40, 0x40};
    write_be16(frame + 2, (uint16_t)(len + 6));
    write_be16(frame + 4, id);
    if (len) memcpy(frame + 6, body, len);
    mhi2_capture_driver_frame(frame, len + 6, -1);
}

/* Messages from the config, and the driver's location component with VehicleSpeedData. */
static const uint8_t offer[] = {0,6,0,6,0xA1,0x01, 0,8,0,7,0xA1,0x00,0xA1,0x02,
                                0,14,0,22, 0,6,0,0,0,9, 0,4,0,20};

static size_t identify(uint8_t *p, size_t capacity) {
    memcpy(p, offer, sizeof(offer));
    return mhi2_capture_identify(p, sizeof(offer), capacity);
}

int main(void) {
    uint8_t p[512];
    iap2_tlv_t info, state, engine;
    packet_thread = pthread_self();
    mhi2_capture_log_init();
    mhi2_capture_enable_subscription(sender);

    incoming(0xAA05, NULL, 0);
    incoming(0x1D00, NULL, 0);
    assert(identify(p, sizeof(offer) + 4) == sizeof(offer) && !memcmp(p, offer, sizeof(offer)));
    incoming(0x1D00, NULL, 0);
    size_t n = identify(p, sizeof(p));
    assert(n > sizeof(offer) && !memcmp(p, offer, sizeof(offer)));
    assert(iap2_find_tlv(p, n, 20, &info) && iap2_find_tlv(p, n, 21, &state));
    assert(iap2_find_tlv(info.value, info.value_len, 2, &engine));
    assert(engine.value_len == 1 && engine.value[0] == 1); /* diesel, from the environment */
    incoming(0x1D02, NULL, 0);

    /* Values arrive on the bus all the time; nothing goes out before the phone asks. */
    usleep(1500000);
    assert(!get(&statuses) && !get(&speeds));

    const uint8_t want_status[] = {0,4,0,3, 0,4,0,4, 0,4,0,6};
    const uint8_t want_speed[] = {0,4,0,1, 0,4,0,4};
    fail_status = 1; /* a status goes out only on change, so a failed one is repeated */
    incoming(0xA100, want_status, sizeof(want_status));
    await(&statuses, 1);
    const uint8_t expected[] = {0x40,0x40,0,23,0xA1,0x01, 0,6,0,3,2,83, 0,6,0,4,0xFF,0xFB,
                                0,5,0,6,1};                    /* 595 km, -5 C, warning */
    assert(status_len == sizeof(expected) && !memcmp(status, expected, sizeof(expected)));

    slow_speed = 1;
    incoming(0xFFFA, want_speed, sizeof(want_speed));
    await(&speeds, 3);
    pthread_mutex_lock(&lock);
    const char *sentence = (const char *)speed + 10;
    assert(!strncmp(sentence, "$PASCD,", 7) && strstr(sentence, ",C,D,0,5,0.00,13.890,"));
    pthread_mutex_unlock(&lock);
    assert(get(&statuses) == 1);

    incoming(0xFFFC, NULL, 0);
    usleep(300000);
    unsigned stopped = get(&speeds);
    usleep(1500000);
    assert(get(&speeds) == stopped);

    /* After a rejection the driver's own Identify goes out unchanged. */
    incoming(0x1D03, NULL, 0);
    assert(identify(p, sizeof(p)) == sizeof(offer));
    puts("done");
    fflush(stdout);
    getchar();
    mhi2_capture_shutdown();
    return 0;
}
