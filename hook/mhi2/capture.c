#include "capture.h"
#include "../routeguidance/rgd_hook.h"

/* Supply only the framework services reached by rgd_hook.c. The shipping
 * MHI2Q framework and its interposers are deliberately absent from this DSO. */
static hook_context_t g_ctx;
static pthread_mutex_t g_capture_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_owner_pid;
static bool g_stopping;
static bool g_bus_started;
static bool g_capture_started;
extern void rgd_periodic_tick(void);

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
    if (!g_stopping) rgd_periodic_tick();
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

void carplay_on_iap2_msg(const uint8_t *data, size_t len) {
    if (capture_owner() && capture_owner() != (int)getpid()) return;
    if (!valid_frame(data, len)) return;
    uint16_t id = read_be16(data + 4);
    bool rgd = id == IAP2_MSG_ROUTE_GUIDANCE_UPDATE ||
               id == IAP2_MSG_ROUTE_GUIDANCE_MANEUVER ||
               id == IAP2_MSG_ROUTE_GUIDANCE_LANE;
    bool reset = id == IAP2_MSG_IDENTIFY_START ||
                 id == IAP2_MSG_IDENTIFY_END || id == 0xAA04;
    if (!rgd && !reset) return;

    pthread_mutex_lock(&g_capture_lock);
    if (g_stopping || (capture_owner() && capture_owner() != (int)getpid())) {
        pthread_mutex_unlock(&g_capture_lock);
        return;
    }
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
        /* rgd_lazy_init registers its timer on the first frame. Replace it
         * before starting the bus threads so resets, capture and the timer
         * always share this lock. */
        bus_set_periodic_tick(capture_tick);
        if (!g_bus_started) {
            hook_result_t rc = bus_init();
            g_bus_started = rc == HOOK_OK || rc == HOOK_ERR_BUSY;
        }
    } else if (g_capture_started) {
        rgd_clear_state(id == IAP2_MSG_IDENTIFY_START ? "new_identify" :
                        id == IAP2_MSG_IDENTIFY_END ? "identify_rejected" : "auth_failed");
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
