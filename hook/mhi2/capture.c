/*
 * iAP2 capture - see capture.h.
 *
 * Supplies only the framework services reached by rgd_hook.c, dest_hook.c, vehicle_hook.c,
 * tel_hook.c and coverart_hook.c.
 * The shipping MHI2Q framework and its interposers are deliberately absent from this DSO.
 *
 * Threads:
 *   - packet thread : the driver's. Only checks a frame, updates the subscription state and
 *     queues the frame.
 *   - frame worker  : parsing, the route caches and bus output. Never holds g_rgd_lock while
 *     taking g_capture_lock.
 *     Also sends the call commands, which tel_hook.c gets on the bus reader.
 *   - send worker   : one route-guidance request at a time, with no lock held.
 *   - vehicle sender: vehicle_hook.c gets commands on the bus reader, and a slow phone must
 *     not hold up the bus.
 *   - dest_hook.c has its own lock and worker, and sends with no lock held: from the frame
 *     worker or its own, never on the packet thread.
 *   - cover worker  : cover.c, asks the driver for the artwork file.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "capture.h"

#include "cover.h"
#include "subscription.h"
#include "../routeguidance/rgd_hook.h"
#include "../destination/dest_hook.h"
#include "../vehicle/vehicle_hook.h"
#include "../telephony/tel_hook.h"

DEFINE_LOG_MODULE(TT_RGI);

#define DEST_FRAME_MAX              256
#define VEHICLE_FRAME_MAX           256
#define CALL_FRAME_MAX              64
#define QUEUE_MAX                   64

#define IDENT_LIST_SENT             6
#define IDENT_LIST_RECV             7
#define IDENT_VEHICLE_INFORMATION   20
#define IDENT_VEHICLE_STATUS        21
#define IDENT_LOCATION_INFORMATION  22
#define VEH_INFO_MAPS_DISPLAY_NAME  8       /* inside component 20 */
#define LOCATION_VEHICLE_SPEED      20      /* inside component 22 */

static uint64_t now_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* Lock order: g_capture_lock, then g_rgd_lock. The queue and vehicle locks are leaves. */
static pthread_mutex_t g_capture_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_rgd_lock = PTHREAD_MUTEX_INITIALIZER;

/* Capture lock; g_owner_pid is atomic and also read without it. */
static int g_owner_pid;
static bool g_stopping;
static bool g_rgd_seen;             /* route data or a prepared Identify was seen */
static bool g_dest_prepared;        /* this Identify offers destination sharing */
static bool g_vehicle_prepared;     /* this Identify offers vehicle data */
static bool g_calls_prepared;       /* this Identify offers call control */
static mhi2_subscription_t g_subscription;
static int (*g_send_frame)(const uint8_t*, size_t);
static bool g_send_inflight;
static bool g_send_warned;
static bool g_link;                 /* messages come from the wireless daemon */
static uint64_t g_send_started;

/* Route-guidance lock. */
static hook_context_t g_ctx;
static bool g_bus_started;
static bool g_rgd_running;
static bool g_rgd_stopped;

/* Set once by dest_setup, vehicle_setup and calls_setup; the contexts belong to the frame worker. */
static pthread_once_t g_dest_once = PTHREAD_ONCE_INIT;
static bool g_dest_on;
static hook_context_t g_dest_ctx;
static pthread_once_t g_vehicle_once = PTHREAD_ONCE_INIT;
static bool g_vehicle_on;
static hook_context_t g_vehicle_ctx;
static pthread_once_t g_calls_once = PTHREAD_ONCE_INIT;
static bool g_calls_on;
static hook_context_t g_calls_ctx;
static bool g_calls_requested;      /* frame worker: asked for call state in this session */

extern const hook_module_def_t dest_module_def;
extern void rgd_periodic_tick(void);
static void capture_tick(void);
static int capture_owner(void);

/* ---------------- optional modules ---------------- */

static void dest_setup(void) {
    const char* enabled = getenv("MHI2_DEST_SHARE");
    if (!enabled || strcmp(enabled, "1")) return;
    dest_module_def.on_init();
    g_dest_on = true;
}

static bool dest_on(void) {
    pthread_once(&g_dest_once, dest_setup);
    return g_dest_on;
}

static void vehicle_setup(void) {
    const char* enabled = getenv("MHI2_VEHICLE_DATA");
    if (!enabled || strcmp(enabled, "1")) return;
    vehicle_module_def.on_init();
    g_vehicle_on = true;
}

static bool vehicle_on(void) {
    pthread_once(&g_vehicle_once, vehicle_setup);
    return g_vehicle_on;
}

static bool vehicle_message(uint16_t id) {
    return id == MHI2_MSG_START_VEHICLE || id == MHI2_MSG_STOP_VEHICLE ||
           id == IAP2_MSG_START_LOCATION || id == IAP2_MSG_STOP_LOCATION;
}

static void calls_setup(void) {
    const char* enabled = getenv("MHI2_CALLS");
    if (!enabled || strcmp(enabled, "1")) return;
    tel_module_def.on_init();
    g_calls_on = true;
}

static bool calls_on(void) {
    pthread_once(&g_calls_once, calls_setup);
    return g_calls_on;
}

/* Call state, signal and carrier, battery: the driver asks for all three by itself. */
static bool calls_message(uint16_t id) {
    return id == MHI2_MSG_CALL_STATE || id == MHI2_MSG_COMMUNICATIONS || id == MHI2_MSG_POWER;
}

static bool calls_command(uint16_t id) {
    return id == MHI2_MSG_ACCEPT_CALL || id == MHI2_MSG_END_CALL || id == MHI2_MSG_SWAP_CALLS ||
           id == MHI2_MSG_HOLD_STATUS || id == MHI2_MSG_MUTE_STATUS;
}

/* ---------------- vehicle sender ---------------- */

/* The newest unsent status and speed message. Status goes out only when a value
 * changes, so it is retried; an old speed sentence is worthless and is dropped. */
typedef struct {
    size_t len;
    uint64_t retry_at;
    uint8_t frame[VEHICLE_FRAME_MAX];
} vehicle_slot_t;
static pthread_mutex_t g_vehicle_lock = PTHREAD_MUTEX_INITIALIZER; /* leaf */
static pthread_cond_t g_vehicle_cond = PTHREAD_COND_INITIALIZER;
static vehicle_slot_t g_vehicle_status, g_vehicle_speed;
static uint64_t g_vehicle_session;
static bool g_vehicle_thread, g_vehicle_stopping;

static void* vehicle_sender(void* arg) {
    (void)arg;
    pthread_mutex_lock(&g_vehicle_lock);
    while (!g_vehicle_stopping) {
        uint64_t now = now_monotonic_ms();
        vehicle_slot_t* slot = g_vehicle_status.len && now >= g_vehicle_status.retry_at
                                   ? &g_vehicle_status
                                   : g_vehicle_speed.len ? &g_vehicle_speed : NULL;
        if (!slot) {
            if (g_vehicle_status.len) { /* only waiting for its retry time */
                pthread_mutex_unlock(&g_vehicle_lock);
                usleep(100000);
                pthread_mutex_lock(&g_vehicle_lock);
            } else pthread_cond_wait(&g_vehicle_cond, &g_vehicle_lock);
            continue;
        }
        vehicle_slot_t work = *slot;
        uint64_t session = g_vehicle_session;
        slot->len = 0;
        pthread_mutex_unlock(&g_vehicle_lock);

        pthread_mutex_lock(&g_capture_lock);
        int (*send)(const uint8_t*, size_t) = g_stopping ? NULL : g_send_frame;
        pthread_mutex_unlock(&g_capture_lock);
        int result = send ? send(work.frame, work.len) : ECANCELED;
        uint16_t id = read_be16(work.frame + 4);
        if (result || id == MHI2_MSG_VEHICLE_STATUS)
            LOG_INFO(LOG_MODULE, "TT vehicle send 0x%04X result=%d", id, result);

        pthread_mutex_lock(&g_vehicle_lock);
        if (result && slot == &g_vehicle_status && !slot->len && session == g_vehicle_session) {
            *slot = work;
            slot->retry_at = now_monotonic_ms() + 1000;
        }
    }
    pthread_mutex_unlock(&g_vehicle_lock);
    return NULL;
}

static hook_result_t vehicle_queue(uint16_t id, const uint8_t* data, size_t len) {
    if (len > VEHICLE_FRAME_MAX - 6 || !len || !data) return HOOK_ERR_PARAM;
    hook_result_t rc = HOOK_ERR_INIT;
    pthread_mutex_lock(&g_vehicle_lock);
    if (!g_vehicle_thread && !g_vehicle_stopping) {
        pthread_t thread;
        pthread_attr_t attr;
        if (!pthread_attr_init(&attr)) {
            g_vehicle_thread = !pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) &&
                               !pthread_create(&thread, &attr, vehicle_sender, NULL);
            pthread_attr_destroy(&attr);
        }
    }
    if (g_vehicle_thread && !g_vehicle_stopping) {
        vehicle_slot_t* slot = id == MHI2_MSG_VEHICLE_STATUS ? &g_vehicle_status : &g_vehicle_speed;
        slot->frame[0] = slot->frame[1] = 0x40;
        write_be16(slot->frame + 2, (uint16_t)(len + 6));
        write_be16(slot->frame + 4, id);
        memcpy(slot->frame + 6, data, len);
        slot->len = len + 6;
        slot->retry_at = 0;
        pthread_cond_signal(&g_vehicle_cond);
        rc = HOOK_OK;
    }
    pthread_mutex_unlock(&g_vehicle_lock);
    return rc;
}

/* Nothing meant for the old session may reach the next one. */
static void vehicle_discard(bool stop) {
    pthread_mutex_lock(&g_vehicle_lock);
    ++g_vehicle_session;
    g_vehicle_status.len = g_vehicle_speed.len = 0;
    if (stop) {
        g_vehicle_stopping = true;
        pthread_cond_signal(&g_vehicle_cond);
    }
    pthread_mutex_unlock(&g_vehicle_lock);
}

/* ---------------- frame queue ---------------- */

/* Frames, route resets, session changes and call commands for the worker, in arrival order. */
typedef struct queued {
    struct queued* next;
    uint64_t generation;
    const char* reset;   /* set: clear the route state for this reason */
    uint16_t session;    /* set: session message for the optional modules */
    bool send;           /* set: data goes to the phone */
    bool file;           /* set: data is a file-transfer payload */
    size_t len;
    uint8_t data[];
} queued_t;
static pthread_mutex_t g_queue_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_queue_cond = PTHREAD_COND_INITIALIZER;
static queued_t* g_queue_head, *g_queue_tail;
static unsigned g_queue_count;
static bool g_queue_stopping;
static bool g_worker_started;
static bool g_queue_warned;
static void* frame_worker(void* arg);

static queued_t* new_item(const uint8_t* data, size_t len) {
    queued_t* item = calloc(1, sizeof(*item) + len);
    if (!item) return NULL;
    item->len = len;
    if (len) memcpy(item->data, data, len);
    return item;
}

/* Takes the item. */
static bool enqueue_new(queued_t* item) {
    if (!item) return false;
    pthread_mutex_lock(&g_queue_lock);
    if (g_queue_stopping || g_queue_count >= QUEUE_MAX) {
        bool warn = !g_queue_stopping && !g_queue_warned;
        g_queue_warned = g_queue_warned || warn;
        pthread_mutex_unlock(&g_queue_lock);
        if (warn) LOG_WARN(LOG_MODULE, "TT RGI worker behind; dropping frames");
        free(item);
        return false;
    }
    if (!g_worker_started) {
        pthread_t thread;
        pthread_attr_t attr;
        if (!pthread_attr_init(&attr)) {
            if (!pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) &&
                !pthread_create(&thread, &attr, frame_worker, NULL))
                g_worker_started = true;
            pthread_attr_destroy(&attr);
        }
        if (!g_worker_started) {
            pthread_mutex_unlock(&g_queue_lock);
            free(item);
            return false;
        }
    }
    if (g_queue_tail) g_queue_tail->next = item;
    else g_queue_head = item;
    g_queue_tail = item;
    ++g_queue_count;
    pthread_cond_signal(&g_queue_cond);
    pthread_mutex_unlock(&g_queue_lock);
    return true;
}

static bool enqueue_item(uint64_t generation, const char* reset, uint16_t session, bool send,
                         const uint8_t* data, size_t len) {
    queued_t* item = new_item(data, len);
    if (!item) return false;
    item->generation = generation;
    item->reset = reset;
    item->session = session;
    item->send = send;
    return enqueue_new(item);
}

static void enqueue(uint64_t generation, const char* reset, uint16_t session,
                    const uint8_t* data, size_t len) {
    enqueue_item(generation, reset, session, false, data, len);
}

/* ---------------- route-guidance requests ---------------- */

typedef struct {
    uint8_t frame[24];
    size_t len;
    uint64_t generation;
    int (*send)(const uint8_t*, size_t);
} send_work_t;

static void* send_worker(void* arg) {
    send_work_t* work = arg;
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
        if (!result && work->generation == g_subscription.generation &&
            id == IAP2_MSG_ROUTE_GUIDANCE_STOP && g_rgd_seen) enqueue(work->generation, "subscription_stopped", 0, NULL, 0);
    }
    g_send_inflight = false;
    pthread_mutex_unlock(&g_capture_lock);
    free(work);
    return NULL;
}

/* Caller holds g_rgd_lock. */
static void start_bus_locked(void) {
    if (!g_bus_started && !g_rgd_stopped) {
        /* Initialize before the timer thread exists: the parser's first-use
         * callback registration must not replace our serialized timer later. */
        rgd_init();
        g_rgd_running = true;
        bus_set_periodic_tick(capture_tick);
        hook_result_t rc = bus_init();
        g_bus_started = rc == HOOK_OK || rc == HOOK_ERR_BUSY;
    }
}

void mhi2_capture_enable_subscription(int (*sender)(const uint8_t*, size_t)) {
    pthread_mutex_lock(&g_capture_lock);
    g_send_frame = sender;
    pthread_mutex_unlock(&g_capture_lock);
}

/* ---------------- Identify ---------------- */

/* The modules edit a whole frame; the driver has only written the parameters
 * so far. Work on a copy, so a failure leaves the driver's bytes alone. */
static size_t module_identify(const hook_module_def_t* module, uint8_t* params,
                              size_t len, size_t capacity) {
    if (!params || len > capacity || capacity > UINT16_MAX - 6) return len;
    uint8_t* frame = calloc(1, capacity + 6);
    if (!frame) return len;
    frame[0] = frame[1] = 0x40;
    write_be16(frame + 2, (uint16_t)(len + 6));
    write_be16(frame + 4, IAP2_MSG_IDENTIFY);
    memcpy(frame + 6, params, len);
    size_t next = module->on_identify(NULL, frame, len + 6, capacity + 6) - 6;
    if (next > len && next <= capacity) {
        memcpy(params, frame + 6, next);
        len = next;
    }
    free(frame);
    return len;
}

static size_t dest_identify(uint8_t* params, size_t len, size_t capacity) {
    len = module_identify(&dest_module_def, params, len, capacity);
    /* Offered once the vehicle component (20) has the name Maps shows (8). */
    iap2_tlv_t vehicle, name;
    g_dest_prepared = params && iap2_find_tlv(params, len, IDENT_VEHICLE_INFORMATION, &vehicle) &&
                      iap2_find_tlv(vehicle.value, vehicle.value_len, VEH_INFO_MAPS_DISPLAY_NAME, &name);
    return len;
}

static size_t vehicle_identify(uint8_t* params, size_t len, size_t capacity) {
    len = module_identify(&vehicle_module_def, params, len, capacity);
    /* Status is component 21; wheel speed is parameter 20 of the driver's own
     * location component (22), from PASCD in the prepared config. */
    iap2_tlv_t status, location, speed;
    g_vehicle_prepared = params && (iap2_find_tlv(params, len, IDENT_VEHICLE_STATUS, &status) ||
                         (iap2_find_tlv(params, len, IDENT_LOCATION_INFORMATION, &location) &&
                          iap2_find_tlv(location.value, location.value_len,
                                        LOCATION_VEHICLE_SPEED, &speed)));
    return len;
}

static bool lists_id(const uint8_t* params, size_t len, uint16_t list, uint16_t id) {
    iap2_tlv_t ids;
    if (!iap2_find_tlv(params, len, list, &ids)) return false;
    for (size_t i = 0; i + 1 < ids.value_len; i += 2)
        if (read_be16(ids.value + i) == id) return true;
    return false;
}

/* Adds the call commands to the messages the car sends. The phone takes them only next to
 * call state, which the driver declares by itself ([telephony] in its config). */
static size_t calls_identify(uint8_t* params, size_t len, size_t capacity) {
    static const uint16_t commands[] = {MHI2_MSG_ACCEPT_CALL, MHI2_MSG_END_CALL, MHI2_MSG_SWAP_CALLS,
                                        MHI2_MSG_HOLD_STATUS, MHI2_MSG_MUTE_STATUS};
    uint16_t size = 0;
    if (!params || !lists_id(params, len, IDENT_LIST_SENT, IAP2_MSG_CALL_STATE_START) ||
        !lists_id(params, len, IDENT_LIST_RECV, MHI2_MSG_CALL_STATE)) return len;
    size_t start = iap2_find_tlv_offset(params, len, IDENT_LIST_SENT, &size);
    uint8_t add[sizeof(commands)];
    size_t n = 0;
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        if (lists_id(params, len, IDENT_LIST_SENT, commands[i])) continue;
        write_be16(add + n, commands[i]);
        n += 2;
    }
    if (len + n > capacity || size + n > UINT16_MAX) return len;
    memmove(params + start + size + n, params + start + size, len - start - size);
    memcpy(params + start + size, add, n);
    write_be16(params + start, (uint16_t)(size + n));
    g_calls_prepared = true;
    return len + n;
}

size_t mhi2_capture_identify(uint8_t* params, size_t len, size_t capacity) {
    if (capture_owner() != (int)getpid()) return len;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping && g_send_frame) {
        len = mhi2_subscription_identify(&g_subscription, params, len, capacity);
        LOG_INFO(LOG_MODULE, "TT Identify prepared=%d component=%u rejected=%d",
                 g_subscription.prepared, g_subscription.component, g_subscription.rejected);
        g_dest_prepared = g_vehicle_prepared = g_calls_prepared = false;
        /* Before destinations: those only add a name to the vehicle component. */
        if (vehicle_on() && !g_subscription.rejected) {
            len = vehicle_identify(params, len, capacity);
            LOG_INFO(LOG_MODULE, "TT Identify vehicle data=%d", g_vehicle_prepared);
        }
        if (dest_on() && !g_subscription.rejected) {
            len = dest_identify(params, len, capacity);
            LOG_INFO(LOG_MODULE, "TT Identify destination sharing=%d", g_dest_prepared);
        }
        if (calls_on() && !g_subscription.rejected) {
            len = calls_identify(params, len, capacity);
            LOG_INFO(LOG_MODULE, "TT Identify calls=%d", g_calls_prepared);
        }
        if (g_subscription.prepared || g_dest_prepared || g_vehicle_prepared || calls_on() ||
            mhi2_cover_on()) {
            /* Once per process; the bus must run before the phone answers. */
            g_rgd_seen = g_rgd_seen || g_subscription.prepared;
            pthread_mutex_lock(&g_rgd_lock);
            start_bus_locked();
            pthread_mutex_unlock(&g_rgd_lock);
        }
    }
    pthread_mutex_unlock(&g_capture_lock);
    return len;
}

/* ---------------- process and framework services ---------------- */

static int capture_owner(void) {
    return __atomic_load_n(&g_owner_pid, __ATOMIC_RELAXED);
}

void mhi2_capture_log_init(void) {
    if (capture_owner() && capture_owner() != (int)getpid()) return;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping) {
        __atomic_store_n(&g_owner_pid, (int)getpid(), __ATOMIC_RELAXED);
        log_config_t cfg = LOG_CONFIG_DEFAULT;
        cfg.log_path = g_link ? "/tmp/carplay_wireless_phone.log" : "/tmp/carplay_mm_ipod.log";
        if (log_verbose()) cfg.min_level = LOG_LEVEL_INFO;
        log_init(&cfg);
    }
    pthread_mutex_unlock(&g_capture_lock);
}

hook_context_t* hook_framework_get_context(void) { return &g_ctx; }
bool hook_is_ready(void) { return false; }
/* coverart_hook.c: is this the process with the phone link? */
int hook_process_is_dio_manager(void) {
    return !capture_owner() || capture_owner() == (int)getpid();
}

/* On the bus reader, or on the frame worker for StartCallStateUpdates. */
static hook_result_t calls_queue(uint16_t id, const uint8_t* data, size_t len) {
    uint8_t frame[CALL_FRAME_MAX];
    if (len > sizeof(frame) - 6 || (len && !data)) return HOOK_ERR_PARAM;
    pthread_mutex_lock(&g_capture_lock);
    bool ready = !g_stopping && g_send_frame && g_calls_prepared;
    uint64_t generation = g_subscription.generation;
    pthread_mutex_unlock(&g_capture_lock);
    if (!ready) return HOOK_ERR_INIT;
    frame[0] = frame[1] = 0x40;
    write_be16(frame + 2, (uint16_t)(len + 6));
    write_be16(frame + 4, id);
    if (len) memcpy(frame + 6, data, len);
    return enqueue_item(generation, NULL, 0, true, frame, len + 6) ? HOOK_OK : HOOK_ERR_IO;
}

hook_result_t hook_inject_message(uint16_t id, const uint8_t* data, size_t len) {
    if (calls_command(id)) return calls_queue(id, data, len);
    if (id == MHI2_MSG_VEHICLE_STATUS || id == IAP2_MSG_LOCATION_INFO) return vehicle_queue(id, data, len);
    /* rgd_hook.c's own requests stay off; subscription.c makes those. */
    if (id != IAP2_MSG_DEST_INFO_START && id != IAP2_MSG_DEST_INFO_STOP &&
        id != IAP2_MSG_DEST_INFO_STATUS) return HOOK_ERR_INIT;
    uint8_t frame[DEST_FRAME_MAX];
    if (len > sizeof(frame) - 6 || (len && !data)) return HOOK_ERR_PARAM;
    pthread_mutex_lock(&g_capture_lock);
    int (*send)(const uint8_t*, size_t) = g_stopping ? NULL : g_send_frame;
    pthread_mutex_unlock(&g_capture_lock);
    if (!send) return HOOK_ERR_INIT;
    frame[0] = frame[1] = 0x40;
    write_be16(frame + 2, (uint16_t)(len + 6));
    write_be16(frame + 4, id);
    if (len) memcpy(frame + 6, data, len);
    int result = send(frame, len + 6);
    LOG_INFO(LOG_MODULE, "TT destination send 0x%04X result=%d", id, result);
    return result ? HOOK_ERR_IO : HOOK_OK;
}

uint8_t* hook_identify_grow(hook_context_t* ctx, size_t old_len,
                          size_t new_len, size_t* capacity) {
    (void)ctx; (void)old_len; (void)new_len; (void)capacity;
    return NULL;
}

static void capture_tick(void) {
    pthread_mutex_lock(&g_rgd_lock);
    if (g_rgd_running) rgd_periodic_tick();
    pthread_mutex_unlock(&g_rgd_lock);
    bool enabled = access("/mnt/app/carplay_tt_norgi", F_OK) != 0;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping) {
        if (g_send_inflight && !g_send_warned && now_monotonic_ms() >= g_send_started + 2000) {
            LOG_WARN(LOG_MODULE, "TT RGI sender still blocked; capture continues, further sends wait");
            g_send_warned = true;
        }
        if (g_send_frame && !g_send_inflight) {
            send_work_t* work = calloc(1, sizeof(*work));
            if (work) {
                work->len = mhi2_subscription_next(&g_subscription, enabled,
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

/* ---------------- frame worker ---------------- */

/* Reject partial/coalesced frames and broken TLV tails before touching state.
 * The existing RGD parsers validate the nested maneuver/lane contents. */
static bool valid_frame(const uint8_t* data, size_t len) {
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

static bool valid_route_frame(const uint8_t* data, size_t len, uint16_t id) {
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

static void process_vehicle(queued_t* item) {
    if (item->session) {
        /* Every session message but these two ends the previous session. The
         * module needs no "accepted" event: the phone asks for each value. */
        if (item->session == IAP2_MSG_IDENTIFY_ACCEPTED ||
            item->session == IAP2_MSG_AUTH_COMPLETE) return;
        vehicle_module_def.on_state(&g_vehicle_ctx, HOOK_EVENT_IDENTIFY_START, NULL);
        vehicle_discard(false);
        return;
    }
    iap2_frame_t frame = {0};
    frame.msgid = read_be16(item->data + 4);
    frame.frame_len = (uint16_t)item->len;
    frame.payload = item->data + 6;
    frame.payload_len = item->len - 6;
    g_vehicle_ctx.direction = MSG_DIR_INCOMING;
    vehicle_module_def.on_message(&g_vehicle_ctx, &frame);
}

/* On the frame worker: dest_hook.c may wait for the driver while it answers. */
static void process_destination(queued_t* item) {
    if (item->session) {
        int event = HOOK_EVENT_IDENTIFY_START; /* anything that ends the old session */
        switch (item->session) {
        case IAP2_MSG_IDENTIFY_ACCEPTED:
            g_dest_ctx.identify_accepted = true;
            event = HOOK_EVENT_IDENTIFY_OK;
            break;
        case IAP2_MSG_AUTH_COMPLETE:
            g_dest_ctx.auth_done = true;
            event = HOOK_EVENT_AUTH_DONE;
            break;
        case IAP2_MSG_IDENTIFY_START:
        case IAP2_MSG_IDENTIFY_END:
            g_dest_ctx.identify_accepted = false;
            break;
        default:
            g_dest_ctx.auth_done = false;
            break;
        }
        dest_module_def.on_state(&g_dest_ctx, event, NULL);
        return;
    }
    pthread_mutex_lock(&g_rgd_lock);
    start_bus_locked();
    bool running = g_bus_started && !g_rgd_stopped;
    pthread_mutex_unlock(&g_rgd_lock);
    if (!running) return;
    iap2_frame_t frame = {0};
    frame.msgid = IAP2_MSG_DEST_INFO;
    frame.frame_len = (uint16_t)item->len;
    frame.payload = item->data + 6;
    frame.payload_len = item->len - 6;
    g_dest_ctx.direction = MSG_DIR_INCOMING;
    dest_module_def.on_message(&g_dest_ctx, &frame);
}

/* The driver asks for call state in an older form of the message, with none of today's
 * parameters. Ask once per session for the ones tel_hook.c reads. */
static void request_calls(void) {
    static const uint8_t params[] = {0,4,0,0, 0,4,0,1, 0,4,0,2, 0,4,0,3, 0,4,0,4,
                                     0,4,0,7, 0,4,0,9, 0,4,0,11};
    if (g_calls_requested) return;
    g_calls_requested = calls_queue(IAP2_MSG_CALL_STATE_START, params, sizeof(params)) == HOOK_OK;
}

static void process_calls(queued_t* item) {
    if (item->session) {
        if (item->session == IAP2_MSG_IDENTIFY_ACCEPTED ||
            item->session == IAP2_MSG_AUTH_COMPLETE) return;
        g_calls_requested = false;
        tel_module_def.on_state(&g_calls_ctx, HOOK_EVENT_IDENTIFY_START, NULL);
        return;
    }
    iap2_frame_t frame = {0};
    frame.msgid = read_be16(item->data + 4);
    frame.frame_len = (uint16_t)item->len;
    frame.payload = item->data + 6;
    frame.payload_len = item->len - 6;
    pthread_mutex_lock(&g_capture_lock);
    bool prepared = g_calls_prepared;
    pthread_mutex_unlock(&g_capture_lock);
    /* Without the commands, Java must not know of the call: it would take the phone keys
     * from the stock software and could not answer. */
    if (frame.msgid == MHI2_MSG_CALL_STATE && !prepared) return;
    g_calls_ctx.direction = MSG_DIR_INCOMING;
    tel_module_def.on_message(&g_calls_ctx, &frame);
    /* These two answer the driver's own requests, so ours cannot overtake them. */
    if (frame.msgid != MHI2_MSG_POWER) request_calls();
}

/* A command for a call of the previous session must not reach the next one. */
static void send_call_command(queued_t* item) {
    pthread_mutex_lock(&g_capture_lock);
    int (*send)(const uint8_t*, size_t) =
        g_stopping || item->generation != g_subscription.generation ? NULL : g_send_frame;
    pthread_mutex_unlock(&g_capture_lock);
    int result = send ? send(item->data, item->len) : ECANCELED;
    if (result) LOG_WARN(LOG_MODULE, "TT call send 0x%04X failed result=%d", read_be16(item->data + 4), result);
    else LOG_INFO(LOG_MODULE, "TT call send 0x%04X", read_be16(item->data + 4));
}

static void process_cover(queued_t* item) {
    if (item->session) {
        if (item->session != IAP2_MSG_IDENTIFY_ACCEPTED && item->session != IAP2_MSG_AUTH_COMPLETE)
            mhi2_cover_reset();
        return;
    }
    pthread_mutex_lock(&g_rgd_lock);
    start_bus_locked();
    pthread_mutex_unlock(&g_rgd_lock);
    mhi2_cover_message(item->data, item->len);
}

static void process(queued_t* item) {
    uint16_t message = item->len ? read_be16(item->data + 4) : 0;
    if (item->send) {
        send_call_command(item);
        return;
    }
    if (item->file) {
        mhi2_cover_file(item->data, item->len);
        return;
    }
    if (calls_on() && (item->session || calls_message(message))) {
        process_calls(item);
        if (!item->session) return;
    }
    if (mhi2_cover_on() && (item->session || message == IAP2_MSG_NOW_PLAYING_UPDATE)) {
        process_cover(item);
        if (!item->session) return;
    }
    if (item->session || message == IAP2_MSG_DEST_INFO || vehicle_message(message)) {
        if (vehicle_on() && message != IAP2_MSG_DEST_INFO) process_vehicle(item);
        if (dest_on() && !vehicle_message(message)) process_destination(item);
        return;
    }
    pthread_mutex_lock(&g_rgd_lock);
    if (g_rgd_stopped) {
        pthread_mutex_unlock(&g_rgd_lock);
        return;
    }
    if (item->reset) {
        if (g_rgd_running) rgd_clear_state(item->reset);
        pthread_mutex_unlock(&g_rgd_lock);
        return;
    }
    uint16_t id = read_be16(item->data + 4);
    iap2_frame_t frame = {0};
    frame.msgid = id;
    frame.frame_len = (uint16_t)item->len;
    frame.payload = item->data + 6;
    frame.payload_len = item->len - 6;
    g_ctx.direction = MSG_DIR_INCOMING;
    g_ctx.msgid = id;
    g_ctx.raw_buf = item->data;
    g_ctx.raw_len = item->len;
    g_rgd_running = true;
    rgd_module_def.on_message(&g_ctx, &frame);
    g_ctx.raw_buf = NULL;
    g_ctx.raw_len = 0;
    /* rgd_init registers its timer on the first frame. Replace it
     * before starting the bus threads so resets, capture and the timer
     * always share the rgd lock. */
    start_bus_locked();
    pthread_mutex_unlock(&g_rgd_lock);

    /* Only well-formed route data of the current Identify marks the
     * subscription as answered. */
    if (!valid_route_frame(item->data, item->len, id)) return;
    pthread_mutex_lock(&g_capture_lock);
    if (!g_stopping && g_send_frame && item->generation == g_subscription.generation)
        mhi2_subscription_observe(&g_subscription, id, -1);
    pthread_mutex_unlock(&g_capture_lock);
}

static void* frame_worker(void* arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_queue_lock);
        while (!g_queue_head && !g_queue_stopping)
            pthread_cond_wait(&g_queue_cond, &g_queue_lock);
        if (g_queue_stopping) {
            pthread_mutex_unlock(&g_queue_lock);
            return NULL;
        }
        queued_t* item = g_queue_head;
        g_queue_head = item->next;
        if (!g_queue_head) g_queue_tail = NULL;
        --g_queue_count;
        pthread_mutex_unlock(&g_queue_lock);
        process(item);
        free(item);
    }
}

/* ---------------- entry points ---------------- */

void carplay_on_iap2_msg(const uint8_t* data, size_t len) {
    mhi2_capture_driver_frame(data, len, -1);
}

/* On the driver's packet thread: no parsing, no bus output, no file I/O. */
void mhi2_capture_driver_frame(const uint8_t* data, size_t len, int authenticated) {
    if (capture_owner() && capture_owner() != (int)getpid()) return;
    if (!valid_frame(data, len)) return;
    uint16_t id = read_be16(data + 4);
    bool rgd = id == IAP2_MSG_ROUTE_GUIDANCE_UPDATE ||
               id == IAP2_MSG_ROUTE_GUIDANCE_MANEUVER ||
               id == IAP2_MSG_ROUTE_GUIDANCE_LANE;
    /* Messages one of the optional modules handles. */
    bool request = (id == IAP2_MSG_DEST_INFO && dest_on()) || (vehicle_message(id) && vehicle_on()) ||
                   (calls_message(id) && calls_on()) ||
                   (id == IAP2_MSG_NOW_PLAYING_UPDATE && mhi2_cover_on() && mhi2_cover_wants(data, len));
    bool reset = id == IAP2_MSG_IDENTIFY_START ||
                 id == IAP2_MSG_IDENTIFY_END || id == IAP2_MSG_AUTH_REQ_CERT ||
                 id == MHI2_MSG_AUTH_FAILED;
    if (!rgd && !request && !reset && id != IAP2_MSG_IDENTIFY_ACCEPTED &&
        id != IAP2_MSG_AUTH_COMPLETE) return;

    pthread_mutex_lock(&g_capture_lock);
    if (g_stopping || (capture_owner() && capture_owner() != (int)getpid())) {
        pthread_mutex_unlock(&g_capture_lock);
        return;
    }
    /* Session state stays in wire order with the synchronous Identify builder. */
    if (g_send_frame && !rgd && !request)
        mhi2_subscription_observe(&g_subscription, id, authenticated);
    uint64_t generation = g_subscription.generation;
    bool clear = reset && g_rgd_seen;
    /* The phone's answer to an Identify without the offer is not ours. The
     * driver can authenticate first, so its auth bit counts at the start. */
    bool session = !rgd && !request && g_send_frame &&
                   (dest_on() || vehicle_on() || calls_on() || mhi2_cover_on()) &&
                   (id != IAP2_MSG_IDENTIFY_ACCEPTED || g_dest_prepared);
    bool authed = session && id == IAP2_MSG_IDENTIFY_ACCEPTED && g_subscription.authenticated;
    if (id == IAP2_MSG_IDENTIFY_END) g_dest_prepared = g_vehicle_prepared = g_calls_prepared = false;
    if (rgd || request) {
        __atomic_store_n(&g_owner_pid, (int)getpid(), __ATOMIC_RELAXED);
        g_rgd_seen = g_rgd_seen || rgd;
    }
    pthread_mutex_unlock(&g_capture_lock);

    if (authed) enqueue(generation, NULL, IAP2_MSG_AUTH_COMPLETE, NULL, 0);
    if (session) enqueue(generation, NULL, id, NULL, 0);
    if (rgd || request) enqueue(generation, NULL, 0, data, len);
    else if (clear)
        enqueue(generation, id == IAP2_MSG_IDENTIFY_START ? "new_identify" :
                            id == IAP2_MSG_IDENTIFY_END ? "identify_rejected" :
                            id == IAP2_MSG_AUTH_REQ_CERT ? "new_authentication" : "auth_failed",
                0, NULL, 0);
}

void mhi2_capture_link_enable(int (*send)(const uint8_t* frame, size_t len)) {
    pthread_mutex_lock(&g_capture_lock);
    g_link = true;
    pthread_mutex_unlock(&g_capture_lock);
    mhi2_capture_log_init();
    mhi2_capture_enable_subscription(send);
}

/* The daemon waits for an answer to each message, so a full queue only slows it down. */
static void wait_for_room(void) {
    for (int i = 0; i < 200; ++i, usleep(5000)) {
        pthread_mutex_lock(&g_queue_lock);
        bool room = g_queue_count < QUEUE_MAX / 2;
        pthread_mutex_unlock(&g_queue_lock);
        if (room) return;
    }
}

/* The daemon starts a link once the phone has accepted the Identify and the car's chip, and it
 * has offered everything itself: the modules only learn from a copy what the phone was told. */
static void link_begin(const uint8_t* identify, size_t len) {
    static const uint8_t start[] = {0x40, 0x40, 0, 6, IAP2_MSG_IDENTIFY_START >> 8, IAP2_MSG_IDENTIFY_START & 0xFF};
    static const uint8_t accepted[] = {0x40, 0x40, 0, 6, IAP2_MSG_IDENTIFY_ACCEPTED >> 8, IAP2_MSG_IDENTIFY_ACCEPTED & 0xFF};
    uint8_t* params = malloc(len);
    if (!params) return;
    memcpy(params, identify + 6, len - 6);
    mhi2_capture_driver_frame(start, sizeof(start), 1);
    mhi2_capture_identify(params, len - 6, len - 6);
    mhi2_capture_driver_frame(accepted, sizeof(accepted), 1);
    free(params);
}

int mhi2_capture_link(unsigned kind, const uint8_t* data, size_t len) {
    if (!g_link || !data || !len) return 0;
    wait_for_room();
    if (kind == MHI2_LINK_FILE) {
        if (!mhi2_cover_on()) return 1;
        queued_t* item = new_item(data, len);
        if (item) item->file = true;
        return enqueue_new(item);
    }
    if (!valid_frame(data, len)) return 0;
    if (kind == MHI2_LINK_BEGIN) link_begin(data, len);
    else mhi2_capture_driver_frame(data, len, 1);
    return 1;
}

void mhi2_capture_shutdown(void) {
    if (capture_owner() != (int)getpid()) return;
    pthread_mutex_lock(&g_capture_lock);
    if (g_stopping) {
        pthread_mutex_unlock(&g_capture_lock);
        return;
    }
    g_stopping = true;
    pthread_mutex_unlock(&g_capture_lock);

    pthread_mutex_lock(&g_queue_lock);
    g_queue_stopping = true;
    while (g_queue_head) {
        queued_t* item = g_queue_head;
        g_queue_head = item->next;
        free(item);
    }
    g_queue_tail = NULL;
    g_queue_count = 0;
    pthread_cond_broadcast(&g_queue_cond);
    pthread_mutex_unlock(&g_queue_lock);

    if (dest_on()) dest_module_def.on_shutdown();
    if (vehicle_on()) {
        vehicle_module_def.on_shutdown();
        vehicle_discard(true);
    }
    if (calls_on()) tel_module_def.on_shutdown();
    if (mhi2_cover_on()) mhi2_cover_stop();

    /* Waits for a frame the worker is processing; later ones are skipped. */
    pthread_mutex_lock(&g_rgd_lock);
    if (g_rgd_running) rgd_shutdown();
    g_rgd_running = false;
    g_rgd_stopped = true;
    bool bus = g_bus_started;
    pthread_mutex_unlock(&g_rgd_lock);
    if (bus) bus_shutdown();
    log_shutdown();
}

__attribute__((destructor)) static void capture_destructor(void) {
    mhi2_capture_shutdown();
}
