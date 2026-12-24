/*
 * Cover art - see cover.h.
 *
 * On the MHI2Q coverart_hook.c reads the artwork file off the link. Here the iAP2 driver has
 * already received it: a NowPlayingUpdate names the file, the driver accepts the transfer and
 * keeps the bytes of the newest named file for its artwork request (transport.c). Stock never
 * makes that request. The worker below does, and gives coverart_hook.c the same Setup and data
 * payloads it would have seen on the link.
 *
 * The driver does not say when a file is complete, so the worker asks a few times a second
 * until it has as many bytes as the phone announced.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "cover.h"

#include "../coverart/coverart_hook.h"

DEFINE_LOG_MODULE(TT_COVER);

#define SETTLE_MS           150     /* the driver drops the previous song's file meanwhile */
#define READ_MS             250
#define TRANSFER_MS         20000
/* iOS may send a placeholder first and then the real image under the same file id. */
#define REPLACED_MS         1000
#define REPLACED_FOR_MS     10000
#define STEP_MS             50

#define COVER_MAX_BYTES     800000  /* as in coverart_hook.c */
#define CHUNK_MAX           32768

#define NOW_PLAYING_ITEM    0       /* the song's attributes; group 1 is the play position */
#define ITEM_ARTWORK_FILE   26

/* File-transfer payloads: file id, operation, then the size and type or the data. */
#define FILE_SETUP          4
#define FILE_FIRST          0x80
#define FILE_LAST           0x40
#define FILE_TYPE_ARTWORK   2

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static bool g_on;

/* Held while a payload or a message goes to coverart_hook.c, so an image cannot slip in
 * behind the next song's announcement. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static int (*g_reader)(uint8_t*, uint32_t, uint32_t*);
static unsigned g_request;          /* counts announcements and resets */
static int g_file = -1;             /* the announced file, -1 for none */
static bool g_worker_started;
static bool g_stopping;

static uint64_t now_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void cover_setup(void) {
    const char* enabled = getenv("MHI2_COVER_ART");
    if (!enabled || strcmp(enabled, "1")) return;
    coverart_module_def.on_init();
    g_on = true;
}

bool mhi2_cover_on(void) {
    pthread_once(&g_once, cover_setup);
    return g_on;
}

/* ---------------- fetching ---------------- */

static bool current(unsigned request) {
    pthread_mutex_lock(&g_lock);
    bool same = !g_stopping && request == g_request;
    pthread_mutex_unlock(&g_lock);
    return same;
}

static bool wait_ms(unsigned request, unsigned ms) {
    for (unsigned waited = 0; waited < ms; waited += STEP_MS) {
        usleep(STEP_MS * 1000);
        if (!current(request)) return false;
    }
    return true;
}

/* The whole file, or NULL while it is not there yet. */
static uint8_t* read_file(uint32_t* size) {
    uint32_t announced = 0, count = 0;
    pthread_mutex_lock(&g_lock);
    int (*reader)(uint8_t*, uint32_t, uint32_t*) = g_reader;
    pthread_mutex_unlock(&g_lock);
    if (!reader || reader(NULL, 0, &announced) || !announced || announced > COVER_MAX_BYTES)
        return NULL;
    uint8_t* data = malloc(announced);
    if (!data) return NULL;
    if (reader(data, announced, &count) || count != announced) {
        free(data);
        return NULL;
    }
    *size = announced;
    return data;
}

/* Caller holds g_lock. */
static void feed(uint8_t file, const uint8_t* data, uint32_t size) {
    uint8_t setup[12] = {file, FILE_SETUP};
    write_be32(setup + 6, size);
    write_be16(setup + 10, FILE_TYPE_ARTWORK);
    uint8_t* chunk = malloc(CHUNK_MAX + 2);
    if (!chunk) return;
    coverart_wireless_file(setup, sizeof(setup));
    for (uint32_t off = 0; off < size;) {
        uint32_t n = size - off < CHUNK_MAX ? size - off : CHUNK_MAX;
        chunk[0] = file;
        chunk[1] = (uint8_t)((off ? 0 : FILE_FIRST) | (off + n == size ? FILE_LAST : 0));
        memcpy(chunk + 2, data + off, n);
        coverart_wireless_file(chunk, n + 2);
        off += n;
    }
    free(chunk);
}

static void fetch(unsigned request, uint8_t file) {
    bool have = false;
    uint32_t last = 0;
    uint64_t until = now_monotonic_ms() + TRANSFER_MS;
    if (!wait_ms(request, SETTLE_MS)) return;
    do {
        uint32_t size = 0;
        uint8_t* data = read_file(&size);
        if (data) {
            uint32_t hash = 2166136261u; /* FNV-1a */
            for (uint32_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 16777619u;
            if (!have || hash != last) {
                pthread_mutex_lock(&g_lock);
                bool wanted = !g_stopping && request == g_request;
                if (wanted) feed(file, data, size);
                pthread_mutex_unlock(&g_lock);
                if (wanted) LOG_INFO(LOG_MODULE, "TT cover file=%u bytes=%u", file, (unsigned)size);
            }
            free(data);
            if (!have) until = now_monotonic_ms() + REPLACED_FOR_MS;
            have = true;
            last = hash;
        }
        if (!wait_ms(request, have ? REPLACED_MS : READ_MS)) return;
    } while (now_monotonic_ms() < until);
    if (!have) LOG_WARN(LOG_MODULE, "TT cover file=%u did not arrive", file);
}

static void* cover_worker(void* arg) {
    (void)arg;
    unsigned done = 0;
    pthread_mutex_lock(&g_lock);
    while (!g_stopping) {
        if (done == g_request || g_file < 0) {
            pthread_cond_wait(&g_cond, &g_lock);
            continue;
        }
        unsigned request = g_request;
        uint8_t file = (uint8_t)g_file;
        pthread_mutex_unlock(&g_lock);
        fetch(request, file);
        done = request;
        pthread_mutex_lock(&g_lock);
    }
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

/* Caller holds g_lock. */
static void request_locked(int file) {
    ++g_request;
    g_file = file;
    if (file >= 0 && !g_worker_started && !g_stopping) {
        pthread_t thread;
        pthread_attr_t attr;
        if (!pthread_attr_init(&attr)) {
            g_worker_started = !pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) &&
                               !pthread_create(&thread, &attr, cover_worker, NULL);
            pthread_attr_destroy(&attr);
        }
    }
    pthread_cond_signal(&g_cond);
}

/* ---------------- entry points ---------------- */

void mhi2_cover_enable(int (*reader)(uint8_t*, uint32_t, uint32_t*)) {
    pthread_mutex_lock(&g_lock);
    g_reader = reader;
    pthread_mutex_unlock(&g_lock);
}

bool mhi2_cover_wants(const uint8_t* frame, size_t len) {
    iap2_tlv_t item;
    return iap2_find_tlv(frame + 6, len - 6, NOW_PLAYING_ITEM, &item);
}

void mhi2_cover_message(const uint8_t* data, size_t len) {
    hook_context_t ctx = {0};
    iap2_frame_t frame = {0};
    iap2_tlv_t item, file;
    ctx.direction = MSG_DIR_INCOMING;
    frame.msgid = read_be16(data + 4);
    frame.frame_len = (uint16_t)len;
    frame.payload = data + 6;
    frame.payload_len = len - 6;
    bool names_file = iap2_find_tlv(frame.payload, frame.payload_len, NOW_PLAYING_ITEM, &item) &&
                      iap2_find_tlv(item.value, item.value_len, ITEM_ARTWORK_FILE, &file);
    pthread_mutex_lock(&g_lock);
    if (!g_stopping) {
        coverart_module_def.on_message(&ctx, &frame);
        /* The driver takes no file 0; an empty id means the song has no artwork. */
        if (names_file && g_reader)
            request_locked(file.value_len == 1 && file.value[0] ? file.value[0] : -1);
    }
    pthread_mutex_unlock(&g_lock);
}

void mhi2_cover_file(const uint8_t* data, size_t len) {
    pthread_mutex_lock(&g_lock);
    if (!g_stopping) coverart_wireless_file(data, len);
    pthread_mutex_unlock(&g_lock);
}

/* A new phone session: nothing of the old one may appear under it. */
void mhi2_cover_reset(void) {
    pthread_mutex_lock(&g_lock);
    request_locked(-1);
    if (!g_stopping) coverart_module_def.on_transport_recv_reset();
    pthread_mutex_unlock(&g_lock);
}

void mhi2_cover_stop(void) {
    pthread_mutex_lock(&g_lock);
    g_stopping = true;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    coverart_module_def.on_shutdown();
}
