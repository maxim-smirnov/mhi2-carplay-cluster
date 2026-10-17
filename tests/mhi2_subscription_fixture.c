/* Exercise protocol transitions and a genuinely blocked sender with the real
 * capture lock, parser and bus. Including capture exposes only test-local state. */
#include "../hook/mhi2/capture.c"
#include "../hook/framework/bus.c"
#include <assert.h>

static size_t identify_params(uint8_t *p) {
    const uint8_t params[] = {0,8,0,6,0x52,0,0x52,3,
                             0,10,0,7,0x52,1,0x52,2,0x52,4};
    memcpy(p, params, sizeof(params));
    return sizeof(params);
}

static void protocol_tests(void) {
    mhi2_subscription_t s = {0};
    uint8_t p[512], copy[512], frame[24];
    size_t n = identify_params(p);
    memset(p + n, 0xCC, sizeof(p) - n);
    memcpy(copy, p, sizeof(p));
    assert(mhi2_subscription_identify(&s, p, n, n + 1) == n);
    assert(!s.prepared && !memcmp(copy, p, sizeof(p)));
    p[7] = 4; /* missing 0x5203 */
    assert(mhi2_subscription_identify(&s, p, n, sizeof(p)) == n && !s.prepared);
    n = identify_params(p);
    p[n++] = 0; /* truncated root TLV */
    assert(mhi2_subscription_identify(&s, p, n, sizeof(p)) == n && !s.prepared);
    n = identify_params(p);
    size_t component_len = rgd_build_component_tlv(p + n, sizeof(p) - n, 0x10);
    write_be16(p + n + 2, 0x14); /* another component already uses 0x10 */
    n += component_len;
    size_t grown = mhi2_subscription_identify(&s, p, n, sizeof(p));
    assert(grown == n + component_len && s.prepared && s.component == 0x11);
    assert(rgd_extract_component_id(p + n, grown - n) == 0x11);
    memcpy(copy, p, grown);
    assert(mhi2_subscription_identify(&s, p, grown, grown) == grown);
    assert(s.component == 0x11 && s.prepared && !memcmp(copy, p, grown));
    assert(!mhi2_subscription_next(&s, true, 0, frame));
    mhi2_subscription_observe(&s, 0x1D02, -1);
    assert(!mhi2_subscription_next(&s, true, 0, frame));
    mhi2_subscription_observe(&s, 0xAA05, -1);
    assert(!mhi2_subscription_next(&s, false, 0, frame));
    assert(mhi2_subscription_next(&s, true, 0, frame) == 24);
    const uint8_t expected[] = {0x40,0x40,0,24,0x52,0,0,6,0,0,0,0x11,
                               0,4,0,1,0,4,0,2,0,4,0,3};
    assert(!memcmp(frame, expected, sizeof(expected)));
    uint64_t gen = s.generation;
    mhi2_subscription_complete(&s, gen, 0x5200, false, 0);
    assert(!s.active && !mhi2_subscription_next(&s, true, 999, frame));
    assert(mhi2_subscription_next(&s, true, 1000, frame) == 24);
    for (unsigned attempt = 1; attempt <= 6; ++attempt) {
        mhi2_subscription_complete(&s, gen, 0x5200, true, 1000);
        assert(s.retry_at == (attempt < 5 ? 3000 : 11000));
    }
    /* Stop bypasses start backoff; a failure retries on the next one-second tick. */
    assert(mhi2_subscription_next(&s, false, 1001, frame) == 12);
    assert(read_be16(frame + 4) == 0x5203 && read_be16(frame + 10) == 0x11);
    mhi2_subscription_observe(&s, 0x5201, -1);
    assert(!mhi2_subscription_next(&s, true, 999999, frame));
    mhi2_subscription_complete(&s, gen, 0x5203, false, 1002);
    assert(mhi2_subscription_next(&s, false, 2002, frame) == 12);
    mhi2_subscription_complete(&s, gen, 0x5203, true, 2002);
    assert(!s.active && !s.response && !mhi2_subscription_next(&s, false, 2003, frame));
    assert(mhi2_subscription_next(&s, true, 2003, frame) == 24);
    /* A response preceding a send completion must not restart retries. */
    mhi2_subscription_observe(&s, 0x5204, -1);
    mhi2_subscription_complete(&s, gen, 0x5200, true, 2004);
    assert(s.response && !mhi2_subscription_next(&s, true, 999999, frame));
    mhi2_subscription_observe(&s, 0x1D03, -1);
    assert(s.rejected && !s.prepared);
    n = identify_params(p);
    assert(mhi2_subscription_identify(&s, p, n, sizeof(p)) == n && !s.prepared);
    mhi2_subscription_observe(&s, 0x1D00, 1);
    assert(s.authenticated && !s.rejected);
    assert(mhi2_subscription_identify(&s, p, n, sizeof(p)) > n);
    mhi2_subscription_complete(&s, gen, 0x5200, true, 3000);
    assert(!s.active); /* late result from the rejected session */
    mhi2_subscription_observe(&s, 0x1D02, -1);
    assert(mhi2_subscription_next(&s, true, 3000, frame) == 24);
    mhi2_subscription_observe(&s, 0xAA00, -1);
    assert(!s.authenticated && !s.prepared);
    mhi2_subscription_observe(&s, 0xAA05, -1);
    mhi2_subscription_observe(&s, 0x1D00, 0);
    assert(!s.authenticated); /* authoritative native auth snapshot */
    mhi2_subscription_observe(&s, 0xAA04, -1);
    assert(s.rejected && !s.authenticated);

    /* Existing component with duplicate identifiers must not enable sending. */
    mhi2_subscription_observe(&s, 0x1D00, 1);
    n = identify_params(p);
    const uint8_t duplicate[] = {0,16,0,0x1e,0,6,0,0,0,1,0,6,0,0,0,2};
    memcpy(p + n, duplicate, sizeof(duplicate)); n += sizeof(duplicate);
    assert(mhi2_subscription_identify(&s, p, n, sizeof(p)) == n && !s.prepared);
}

static pthread_mutex_t sender_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sender_cond = PTHREAD_COND_INITIALIZER;
static unsigned calls;
static bool released;
static int blocked_sender(const uint8_t *frame, size_t len) {
    assert(len == 24 && read_be16(frame + 4) == 0x5200);
    pthread_mutex_lock(&sender_lock);
    ++calls;
    pthread_cond_broadcast(&sender_cond);
    while (!released) pthread_cond_wait(&sender_cond, &sender_lock);
    pthread_mutex_unlock(&sender_lock);
    return 0;
}
static void await_sender(unsigned count) {
    pthread_mutex_lock(&sender_lock);
    while (calls < count) pthread_cond_wait(&sender_cond, &sender_lock);
    pthread_mutex_unlock(&sender_lock);
}
static void release_sender(void) {
    pthread_mutex_lock(&sender_lock);
    released = true;
    pthread_cond_broadcast(&sender_cond);
    pthread_mutex_unlock(&sender_lock);
    for (;;) {
        pthread_mutex_lock(&g_capture_lock);
        bool done = !g_send_inflight;
        pthread_mutex_unlock(&g_capture_lock);
        if (done) break;
        usleep(1000);
    }
}
static void incoming(uint16_t id) {
    uint8_t frame[] = {0x40,0x40,0,6,0,0};
    write_be16(frame + 4, id);
    mhi2_capture_driver_frame(frame, sizeof(frame), 1);
}
static void prepare_capture(void) {
    uint8_t params[512];
    size_t n = identify_params(params);
    incoming(0x1D00);
    assert(mhi2_capture_identify(params, n, sizeof(params)) > n);
    incoming(0x1D02);
}
static void worker_tests(void) {
    mhi2_capture_log_init();
    mhi2_capture_enable_subscription(blocked_sender);
    prepare_capture();
    assert(g_tick_cb == capture_tick);
    rgd_init(); /* Later first-use setup must not bypass capture's mutex. */
    assert(g_tick_cb == capture_tick);
    /* A queued work item invalidated before scheduling must never reach IPC. */
    send_work_t *stale = calloc(1, sizeof(*stale));
    stale->generation = g_subscription.generation - 1;
    stale->send = blocked_sender;
    send_worker(stale);
    assert(!calls);
    capture_tick();
    await_sender(1);
    incoming(0x1D00); /* reset can finish while the backend is blocked */
    capture_tick();
    pthread_mutex_lock(&sender_lock);
    assert(calls == 1); /* never spawn another blocked sender */
    pthread_mutex_unlock(&sender_lock);
    release_sender();
    pthread_mutex_lock(&g_capture_lock);
    assert(!g_subscription.active && !g_subscription.prepared);
    pthread_mutex_unlock(&g_capture_lock);
    pthread_mutex_lock(&sender_lock);
    released = false;
    pthread_mutex_unlock(&sender_lock);
    prepare_capture();
    /* Invalid nested route data cannot suppress subscription retries. */
    const uint8_t malformed[] = {0x40,0x40,0,13,0x52,4,0,7,0,2,0,3,0};
    carplay_on_iap2_msg(malformed, sizeof(malformed));
    pthread_mutex_lock(&g_capture_lock);
    assert(!g_subscription.response);
    pthread_mutex_unlock(&g_capture_lock);
    capture_tick();
    await_sender(2);
    /* The packet thread never waits for route parsing or bus output. */
    pthread_mutex_lock(&g_rgd_lock);
    const uint8_t route[] = {0x40,0x40,0,11,0x52,1,0,5,0,1,1};
    carplay_on_iap2_msg(route, sizeof(route));
    incoming(0x1D02);
    pthread_mutex_unlock(&g_rgd_lock);
    mhi2_capture_shutdown(); /* shutdown also does not wait for IPC */
    release_sender();
}
int main(void) {
    protocol_tests();
    worker_tests();
    return 0;
}
