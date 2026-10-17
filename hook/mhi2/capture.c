#include "capture.h"
#include "subscription.h"
#include "../routeguidance/rgd_hook.h"

DEFINE_LOG_MODULE(TT_RGI);

static uint64_t now_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* Supply only the framework services reached by rgd_hook.c. The shipping
 * MHI2Q framework and its interposers are deliberately absent from this DSO. */
static hook_context_t g_ctx;
static pthread_mutex_t g_capture_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_owner_pid;
static bool g_stopping;
static bool g_bus_started;
static bool g_capture_started;
static mhi2_subscription_t g_subscription;
static int (*g_send_frame)(const uint8_t *, size_t);
extern void rgd_periodic_tick(void);
static void capture_tick(void);
static int capture_owner(void);
static bool g_send_inflight;
static bool g_send_warned;
static uint64_t g_send_started;

typedef struct {
    uint8_t frame[24];
    size_t len;
    uint64_t generation;
    int (*send)(const uint8_t *, size_t);
} send_work_t;

static void *send_worker(void *arg) {
    send_work_t *work = arg;
    pthread_mutex_lock(&g_capture_lock);
    bool current = !g_stopping && work->generation == g_subscription.generation;
    pthread_mutex_unlock(&g_capture_lock);
    /* Reset can race an IPC already in progress; only its original generation
     * may consume the completion. Never hold the receive lock across IPC. */
    int result = current ? work->send(work->frame, work->len) : ECANCELED;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping) {
        uint16_t id = read_be16(work->frame + 4);
        LOG_INFO(LOG_MODULE, "TT RGI send 0x%04X result=%d current=%d", id, result,
                 work->generation == g_subscription.generation);
        mhi2_subscription_complete(&g_subscription, work->generation, id,
                                    result == 0, now_monotonic_ms());
        if (!result && work->generation == g_subscription.generation && id == 0x5203 &&
            g_capture_started) rgd_clear_state("subscription_stopped");
    }
    g_send_inflight = false;
    pthread_mutex_unlock(&g_capture_lock);
    free(work);
    return NULL;
}

static void start_bus(void) {
    if (!g_bus_started) {
        /* Initialize before the timer thread exists: the parser's first-use
         * callback registration must not replace our serialized timer later. */
        rgd_init();
        g_capture_started = true;
        bus_set_periodic_tick(capture_tick);
        hook_result_t rc = bus_init();
        g_bus_started = rc == HOOK_OK || rc == HOOK_ERR_BUSY;
    }
}

void mhi2_capture_enable_subscription(int (*sender)(const uint8_t *, size_t)) {
    pthread_mutex_lock(&g_capture_lock);
    g_send_frame = sender;
    pthread_mutex_unlock(&g_capture_lock);
}

size_t mhi2_capture_identify(uint8_t *params, size_t len, size_t capacity) {
    if (capture_owner() != (int)getpid()) return len;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping && g_send_frame) {
        len = mhi2_subscription_identify(&g_subscription, params, len, capacity);
        LOG_INFO(LOG_MODULE, "TT Identify prepared=%d component=%u rejected=%d",
                 g_subscription.prepared, g_subscription.component, g_subscription.rejected);
        if (g_subscription.prepared) start_bus();
    }
    pthread_mutex_unlock(&g_capture_lock);
    return len;
}

static int capture_owner(void) {
    return __atomic_load_n(&g_owner_pid, __ATOMIC_RELAXED);
}

void mhi2_capture_log_init(void) {
    if (capture_owner() && capture_owner() != (int)getpid()) return;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping) {
        __atomic_store_n(&g_owner_pid, (int)getpid(), __ATOMIC_RELAXED);
        log_config_t cfg = LOG_CONFIG_DEFAULT;
        cfg.log_path = "/tmp/carplay_mm_ipod.log";
        if (log_verbose()) cfg.min_level = LOG_LEVEL_INFO;
        log_init(&cfg);
    }
    pthread_mutex_unlock(&g_capture_lock);
}

hook_context_t *hook_framework_get_context(void) { return &g_ctx; }
bool hook_is_ready(void) { return false; }
hook_result_t hook_inject_message(uint16_t id, const uint8_t *data, size_t len) {
    (void)id; (void)data; (void)len;
    return HOOK_ERR_INIT;
}
uint8_t *hook_identify_grow(hook_context_t *ctx, size_t old_len,
                          size_t new_len, size_t *capacity) {
    (void)ctx; (void)old_len; (void)new_len; (void)capacity;
    return NULL;
}

static void capture_tick(void) {
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping) {
        if (g_capture_started) rgd_periodic_tick();
        if (g_send_inflight && !g_send_warned && now_monotonic_ms() >= g_send_started + 2000) {
            LOG_WARN(LOG_MODULE, "TT RGI sender still blocked; capture continues, further sends wait");
            g_send_warned = true;
        }
        if (g_send_frame && !g_send_inflight) {
            send_work_t *work = calloc(1, sizeof(*work));
            if (work) {
                work->len = mhi2_subscription_next(&g_subscription,
                    access("/mnt/app/carplay_tt_norgi", F_OK) != 0,
                    now_monotonic_ms(), work->frame);
                work->generation = g_subscription.generation;
                work->send = g_send_frame;
                pthread_t thread;
                pthread_attr_t attr;
                if (!work->len || pthread_attr_init(&attr)) free(work);
                else {
                    if (!pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) &&
                        !pthread_create(&thread, &attr, send_worker, work)) {
                        g_send_inflight = true;
                        g_send_warned = false;
                        g_send_started = now_monotonic_ms();
                    } else free(work);
                    pthread_attr_destroy(&attr);
                }
            }
        }
    }
    pthread_mutex_unlock(&g_capture_lock);
}

/* Reject partial/coalesced frames and broken TLV tails before touching state.
 * The existing RGD parsers validate the nested maneuver/lane contents. */
static bool valid_frame(const uint8_t *data, size_t len) {
    if (!data || len < 6 || len > UINT16_MAX ||
        data[0] != 0x40 || data[1] != 0x40 || read_be16(data + 2) != len)
        return false;
    size_t off = 6;
    while (off < len) {
        if (len - off < 4) return false;
        size_t n = read_be16(data + off);
        if (n < 4 || n > len - off) return false;
        off += n;
    }
    return true;
}

static bool valid_route_frame(const uint8_t *data, size_t len, uint16_t id) {
    switch (id) {
    case IAP2_MSG_ROUTE_GUIDANCE_UPDATE: {
        rgd_update_t update;
        return rgd_parse_update(data, len, &update);
    }
    case IAP2_MSG_ROUTE_GUIDANCE_MANEUVER: {
        rgd_maneuver_t maneuver;
        return rgd_parse_maneuver(data, len, &maneuver);
    }
    default: {
        rgd_lane_guidance_t lanes;
        return rgd_parse_lane_guidance(data, len, &lanes);
    }
    }
}

void carplay_on_iap2_msg(const uint8_t *data, size_t len) {
    mhi2_capture_driver_frame(data, len, -1);
}

void mhi2_capture_driver_frame(const uint8_t *data, size_t len, int authenticated) {
    if (capture_owner() && capture_owner() != (int)getpid()) return;
    if (!valid_frame(data, len)) return;
    uint16_t id = read_be16(data + 4);
    bool rgd = id == IAP2_MSG_ROUTE_GUIDANCE_UPDATE ||
               id == IAP2_MSG_ROUTE_GUIDANCE_MANEUVER ||
               id == IAP2_MSG_ROUTE_GUIDANCE_LANE;
    bool reset = id == IAP2_MSG_IDENTIFY_START ||
                 id == IAP2_MSG_IDENTIFY_END || id == IAP2_MSG_AUTH_REQ_CERT || id == 0xAA04;
    if (!rgd && !reset && id != IAP2_MSG_IDENTIFY_ACCEPTED &&
        id != IAP2_MSG_AUTH_COMPLETE) return;

    pthread_mutex_lock(&g_capture_lock);
    if (g_stopping || (capture_owner() && capture_owner() != (int)getpid())) {
        pthread_mutex_unlock(&g_capture_lock);
        return;
    }
    if (g_send_frame && (!rgd || valid_route_frame(data, len, id)))
        mhi2_subscription_observe(&g_subscription, id, authenticated);
    if (rgd) {
        __atomic_store_n(&g_owner_pid, (int)getpid(), __ATOMIC_RELAXED);
        g_capture_started = true;
        iap2_frame_t frame = {0};
        frame.msgid = id;
        frame.frame_len = (uint16_t)len;
        frame.payload = data + 6;
        frame.payload_len = len - 6;
        g_ctx.direction = MSG_DIR_INCOMING;
        g_ctx.msgid = id;
        g_ctx.raw_buf = data;
        g_ctx.raw_len = len;
        rgd_module_def.on_message(&g_ctx, &frame);
        g_ctx.raw_buf = NULL;
        g_ctx.raw_len = 0;
        /* rgd_init registers its timer on the first frame. Replace it
         * before starting the bus threads so resets, capture and the timer
         * always share this lock. */
        start_bus();
    } else if (reset && g_capture_started) {
        rgd_clear_state(id == IAP2_MSG_IDENTIFY_START ? "new_identify" :
                        id == IAP2_MSG_IDENTIFY_END ? "identify_rejected" :
                        id == IAP2_MSG_AUTH_REQ_CERT ? "new_authentication" : "auth_failed");
    }
    pthread_mutex_unlock(&g_capture_lock);
}

void mhi2_capture_shutdown(void) {
    if (capture_owner() != (int)getpid()) return;
    pthread_mutex_lock(&g_capture_lock);
    if (g_stopping) {
        pthread_mutex_unlock(&g_capture_lock);
        return;
    }
    g_stopping = true;
    if (g_capture_started) rgd_shutdown();
    pthread_mutex_unlock(&g_capture_lock);
    if (g_bus_started) bus_shutdown();
    log_shutdown();
}

__attribute__((destructor)) static void capture_destructor(void) {
    mhi2_capture_shutdown();
}
