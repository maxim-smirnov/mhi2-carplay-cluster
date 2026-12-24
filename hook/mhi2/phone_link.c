/*
 * The wireless phone's messages - see phone_link.h.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "phone_link.h"

#include "capture.h"
#include "phone_status.h"
#include "receiver.h"
#include "../framework/iap2_protocol.h"
#include "../framework/logging.h"
#include "../../wireless/receiver_bridge/semantic_delivery.h"

#include <dlfcn.h>

DEFINE_LOG_MODULE(MHI2PL);

#define FRAME_MAX   512     /* the daemon takes no more */
#define OUT_MAX     32

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;      /* delivery and input order */
static struct cp_semantic_delivery g_delivery;
static int (*g_library)(unsigned, const uint8_t*, size_t);
static bool g_loaded;

static pthread_mutex_t g_out_lock = PTHREAD_MUTEX_INITIALIZER;  /* leaf */
static struct { size_t len; uint8_t data[FRAME_MAX]; } g_out[OUT_MAX];
static unsigned g_out_first, g_out_count;
static bool g_wants_location;

/* ---------------- to the phone ---------------- */

/* Any thread. Waits for the daemon to fetch it, about 50 ms. */
static int send_frame(const uint8_t* frame, size_t len) {
    int error = 0;
    if (!frame || len < 6 || len > FRAME_MAX) return EINVAL;
    pthread_mutex_lock(&g_out_lock);
    if (g_out_count == OUT_MAX) {
        error = EAGAIN;
    } else {
        unsigned slot = (g_out_first + g_out_count++) % OUT_MAX;
        memcpy(g_out[slot].data, frame, len);
        g_out[slot].len = len;
    }
    pthread_mutex_unlock(&g_out_lock);
    return error;
}

static int next_frame(uint8_t* out, size_t capacity) {
    int len = 0;
    pthread_mutex_lock(&g_out_lock);
    if (g_out_count && g_out[g_out_first].len <= capacity) {
        len = (int)g_out[g_out_first].len;
        memcpy(out, g_out[g_out_first].data, (size_t)len);
        g_out_first = (g_out_first + 1) % OUT_MAX;
        --g_out_count;
    }
    pthread_mutex_unlock(&g_out_lock);
    return len;
}

static void forget_output(void) {
    pthread_mutex_lock(&g_out_lock);
    g_out_count = 0;
    g_wants_location = false;
    pthread_mutex_unlock(&g_out_lock);
}

/* ---------------- from the phone ---------------- */

/* The same library mm-ipod gets on a cable, with the same switches (wireless-start.sh). */
static void load_library(void) {
    const char* path = getenv("CARPLAY_PHONE_LIBRARY");
    if (g_loaded) return;
    g_loaded = true;
    if (!path || !*path) return;
    void* handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    void (*enable)(int (*)(const uint8_t*, size_t)) =
        handle ? dlsym(handle, "mhi2_capture_link_enable") : NULL;
    g_library = handle ? dlsym(handle, "mhi2_capture_link") : NULL;
    if (!enable || !g_library) {
        g_library = NULL;
        LOG_WARN(LOG_MODULE, "no route guidance, calls and covers: %s", handle ? path : dlerror());
        return;
    }
    enable(send_frame);
    LOG_INFO(LOG_MODULE, "loaded %s", path);
}

static bool complete(const uint8_t* frame, size_t len) {
    return len >= 6 && frame[0] == 0x40 && frame[1] == 0x40 && read_be16(frame + 2) == len;
}

/* The delivery helper calls this once per message, in order. */
static int receive(unsigned kind, const uint8_t* data, size_t len) {
    if (kind != MHI2_LINK_FILE && !complete(data, len)) return 0;
    if (kind == MHI2_LINK_BEGIN) {
        LOG_INFO(LOG_MODULE, "phone link");
        forget_output();
        phone_status_begin();
        load_library();
    } else if (kind == MHI2_LINK_MESSAGE) {
        uint16_t id = read_be16(data + 4);
        if (id == IAP2_MSG_START_LOCATION || id == IAP2_MSG_STOP_LOCATION) {
            pthread_mutex_lock(&g_out_lock);
            g_wants_location = id == IAP2_MSG_START_LOCATION;
            pthread_mutex_unlock(&g_out_lock);
        }
        phone_status_message(data, len);
    }
    if (g_library) g_library(kind, data, len);
    return 1;
}

void phone_link_reset(void) {
    pthread_mutex_lock(&g_lock);
    memset(&g_delivery, 0, sizeof(g_delivery));
    forget_output();
    pthread_mutex_unlock(&g_lock);
}

bool phone_link_input(const uint8_t* payload, size_t len) {
    pthread_mutex_lock(&g_lock);
    int result = cp_semantic_input(&g_delivery, payload, len, receive);
    pthread_mutex_unlock(&g_lock);
    return result > 0;
}

bool phone_link_song(const uint8_t* frame, size_t len) {
    pthread_mutex_lock(&g_lock);
    int result = receive(MHI2_LINK_MESSAGE, frame, len);
    pthread_mutex_unlock(&g_lock);
    return result > 0;
}

int phone_link_output(uint32_t acknowledged, uint32_t* number, uint8_t* out, size_t capacity) {
    pthread_mutex_lock(&g_lock);
    int len = cp_semantic_output(&g_delivery, acknowledged, next_frame);
    if (len > 0 && (size_t)len <= capacity) memcpy(out, g_delivery.output, (size_t)len);
    else if (len > 0) len = -1;
    *number = g_delivery.output_sequence;
    pthread_mutex_unlock(&g_lock);
    return len;
}

/* ---------------- the iap2 client library dio_manager uses ---------------- */

/* dio_manager reads the status files only while it is connected to the driver of the cable,
 * and gives it the car's position. Over Wi-Fi this is that driver. The struct is the client
 * library's, whose first word is the file descriptor: its other calls fail with EBADF. */
static struct { int fd; uint32_t rest[5]; } g_driver = {-1, {0}};
static volatile bool g_connected;

bool phone_link_connected(void) {
    return g_connected;
}

HOOK_EXPORT void* iap2_connect(const char* device, int flags) {
    static void* (*real)(const char*, int);
    if (receiver_enabled()) {
        LOG_INFO(LOG_MODULE, "the receiver reads the phone's status");
        g_connected = true;
        return &g_driver;
    }
    if (!real) real = dlsym(RTLD_NEXT, "iap2_connect");
    return real ? real(device, flags) : NULL;
}

HOOK_EXPORT int iap2_disconnect(void* driver) {
    static int (*real)(void*);
    if (driver == &g_driver) {
        g_connected = false;
        return 0;
    }
    if (!real) real = dlsym(RTLD_NEXT, "iap2_disconnect");
    return real ? real(driver) : -1;
}

/* One NMEA sentence, about once a second. Only a phone that asked gets it. */
HOOK_EXPORT int iap2_gps_data_send(void* driver, const char* sentence) {
    static int (*real)(void*, const char*);
    uint8_t frame[FRAME_MAX] = {0x40, 0x40};
    if (driver != &g_driver) {
        if (!real) real = dlsym(RTLD_NEXT, "iap2_gps_data_send");
        return real ? real(driver, sentence) : -1;
    }
    pthread_mutex_lock(&g_out_lock);
    bool wanted = g_wants_location && g_out_count < OUT_MAX / 2;
    pthread_mutex_unlock(&g_out_lock);
    size_t len = sentence && wanted ? iap2_build_tlv_str(frame + 6, sizeof(frame) - 6, 0, sentence) : 0;
    if (!len) return 0;
    write_be16(frame + 2, (uint16_t)(len + 6));
    write_be16(frame + 4, IAP2_MSG_LOCATION_INFO);
    send_frame(frame, len + 6);
    return 0;
}
