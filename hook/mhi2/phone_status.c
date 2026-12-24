/*
 * Song, call and network of the wireless phone - see phone_status.h.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "phone_status.h"

#include "../framework/iap2_protocol.h"
#include "../../wireless/receiver_bridge/now_playing.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#define MSG_CALL_STATE          0x4155
#define MSG_COMMUNICATIONS      0x4158

#define TRACK_FIELDS            ((1u << NP_STATUS) - 1)

/* One write is one change for the readers, so a message is collected first. */
typedef struct {
    size_t used;
    char text[4096];
} change_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_song = -1, g_phone = -1, g_device = -1;
static struct np_update g_playing;
static uint64_t g_item;
static bool g_call;                 /* the file may say there is a call */

/* A line that does not fit is left out whole. */
static void add(change_t* change, const char* name, const char* format, ...) {
    char value[NP_TEXT_MAX + 1];
    va_list args;
    va_start(args, format);
    vsnprintf(value, sizeof(value), format, args);
    va_end(args);
    size_t room = sizeof(change->text) - change->used;
    int n = snprintf(change->text + change->used, room, "%s::%s\n", name, value);
    if (n > 0 && (size_t)n < room) change->used += (size_t)n;
}

static void publish(int fd, const change_t* change) {
    if (fd < 0 || !change->used) return;
    while (write(fd, change->text, change->used) < 0 && errno == EINTR) {
    }
}

static const char* name_of(const char* const* names, size_t count, unsigned value) {
    return value < count ? names[value] : "Unknown";
}
#define NAME(names, value) name_of(names, sizeof(names) / sizeof((names)[0]), value)

/* ---------------- song ---------------- */

static void song(const uint8_t* frame, size_t len) {
    static const char* const status[] = {"Stopped", "Playing", "Paused", "SeekForward", "SeekBackward"};
    static const char* const shuffle[] = {"Off", "Songs", "Albums"};
    static const char* const repeat[] = {"Off", "One", "All"};
    struct np_update update, next;
    uint64_t item = 0, next_item = 0;
    int has_item = 0, has_file = 0;
    change_t change = {0};
    if (np_decode_live(frame, len, &update)) return;
    np_frame_meta(frame, len, &has_item, &item, &has_file);
    np_merge_update(&next, &g_playing, &update, &next_item, g_item, has_item, item, has_file);
    g_playing = next;
    g_item = next_item;
    /* All of the song's fields: one the new song does not have must not stay. */
    if (update.mask & TRACK_FIELDS) {
        add(&change, "MediaItemTitle", "%s", next.text[NP_TITLE]);
        add(&change, "MediaItemArtist", "%s", next.text[NP_ARTIST]);
        add(&change, "MediaItemAlbumTitle", "%s", next.text[NP_ALBUM]);
        add(&change, "MediaItemGenre", "%s", next.text[NP_GENRE]);
        add(&change, "MediaItemComposer", "%s", next.text[NP_COMPOSER]);
        add(&change, "MediaItemPlaybackDurationInMilliseconds", "%u", (unsigned)next.number[NP_DURATION]);
    }
    if (update.mask & (1u << NP_STATUS)) add(&change, "PlaybackStatus", "%s", NAME(status, next.number[NP_STATUS]));
    if (update.mask & (1u << NP_ELAPSED))
        add(&change, "PlaybackElapsedTimeInMilliseconds", "%u", (unsigned)next.number[NP_ELAPSED]);
    if (update.mask & (1u << NP_SHUFFLE)) add(&change, "PlaybackShuffleMode", "%s", NAME(shuffle, next.number[NP_SHUFFLE]));
    if (update.mask & (1u << NP_REPEAT)) add(&change, "PlaybackRepeatMode", "%s", NAME(repeat, next.number[NP_REPEAT]));
    if (update.mask & (1u << NP_APP)) add(&change, "PlaybackAppName", "%s", next.text[NP_APP]);
    publish(g_song, &change);
}

/* ---------------- call and network ---------------- */

static bool find(const uint8_t* frame, size_t len, uint16_t id, iap2_tlv_t* out) {
    return iap2_find_tlv(frame + 6, len - 6, id, out);
}

static void add_text(change_t* change, const char* name, const uint8_t* frame, size_t len, uint16_t id) {
    char text[NP_TEXT_MAX + 1];
    iap2_tlv_t tlv;
    if (!find(frame, len, id, &tlv)) return;
    np_text_lenient(text, tlv.value, tlv.value_len);
    add(change, name, "%s", text);
}

static bool number(const uint8_t* frame, size_t len, uint16_t id, unsigned* out) {
    iap2_tlv_t tlv;
    if (!find(frame, len, id, &tlv) || tlv.value_len != 1) return false;
    *out = tlv.value[0];
    return true;
}

/* The phone counts disconnected, sending, ringing, connecting, active, held, disconnecting. The
 * HMI's software knows four of them. */
static void call(const uint8_t* frame, size_t len) {
    static const char* const status[] = {"Disconnected", "Connecting", "Connecting", "Connecting",
                                         "Active", "Holding", "Disconnected"};
    static const char* const direction[] = {"Unknown", "Incoming", "Outgoing"};
    change_t change = {0};
    unsigned value;
    add_text(&change, "CallStatePhoneNumber", frame, len, 0);
    add_text(&change, "CallStateCallerName", frame, len, 1);
    if (number(frame, len, 2, &value)) {
        add(&change, "CallStateStatus", "%s", NAME(status, value));
        g_call = value != 0;
    }
    if (number(frame, len, 3, &value)) add(&change, "CallStateDirection", "%s", NAME(direction, value));
    add_text(&change, "UniqueCallID", frame, len, 4);
    publish(g_phone, &change);
}

static void network(const uint8_t* frame, size_t len) {
    static const char* const bars[] = {"0 bars", "1 bars", "2 bars", "3 bars", "4 bars", "5 bars"};
    static const char* const registration[] = {"Unknown", "Not Registered", "Searching", "Denied",
                                               "Registered Home", "Roaming", "Emergency Calls Only"};
    change_t change = {0};
    unsigned value;
    if (number(frame, len, 0, &value)) add(&change, "TelephonySignalStrength", "%s", NAME(bars, value));
    if (number(frame, len, 1, &value)) add(&change, "TelephonyRegistrationStatus", "%s", NAME(registration, value));
    if (number(frame, len, 2, &value)) add(&change, "TelephonyAirplaneModeStatus", "%u", value ? 1u : 0u);
    add_text(&change, "MobileOperator", frame, len, 4);
    publish(g_phone, &change);
}

/* ---------------- entry points ---------------- */

static int open_empty(const char* path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) fprintf(stderr, "[mhi2-receiver] cannot write %s: errno %d\n", path, errno);
    else fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

void phone_status_open(void) {
    pthread_mutex_lock(&g_lock);
    mkdir(PHONE_STATUS_DIR, 0755);
    if (g_song < 0) g_song = open_empty(PHONE_STATUS_DIR "/nowplaying");
    if (g_phone < 0) g_phone = open_empty(PHONE_STATUS_DIR "/telephony");
    /* The phone's name and language, which the HMI does not use. Stays empty. */
    if (g_device < 0) g_device = open_empty(PHONE_STATUS_DIR "/device");
    pthread_mutex_unlock(&g_lock);
}

void phone_status_begin(void) {
    change_t change = {0};
    phone_status_open();
    pthread_mutex_lock(&g_lock);
    /* The end of a call can get lost with the old link; the new one tells of a running call. */
    if (g_call) add(&change, "CallStateStatus", "Disconnected");
    g_call = false;
    publish(g_phone, &change);
    pthread_mutex_unlock(&g_lock);
}

void phone_status_message(const uint8_t* frame, size_t len) {
    if (!frame || len < 6) return;
    pthread_mutex_lock(&g_lock);
    switch (read_be16(frame + 4)) {
        case IAP2_MSG_NOW_PLAYING_UPDATE: song(frame, len); break;
        case MSG_CALL_STATE: call(frame, len); break;
        case MSG_COMMUNICATIONS: network(frame, len); break;
        default: break;
    }
    pthread_mutex_unlock(&g_lock);
}
