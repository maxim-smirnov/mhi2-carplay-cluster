/* The real capture, cover.c, coverart_hook.c and bus on a stand-in for the driver's artwork
 * store. Commands on stdin, one per line:
 *   msg <hex>                    a frame from the phone
 *   link <hex>                   wireless (first argument "link"): a payload of a file transfer
 *   file <id> <size> <received> <path>   what the driver holds; the newest is the current one */
#include "mhi2/capture.h"
#include "mhi2/cover.h"
#include <assert.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t store[900000];
static uint32_t announced, received;
static pthread_t packet_thread;

static int reader(uint8_t *data, uint32_t capacity, uint32_t *count) {
    assert(!pthread_equal(pthread_self(), packet_thread));
    pthread_mutex_lock(&lock);
    *count = capacity ? (received < capacity ? received : capacity) : announced;
    if (capacity) memcpy(data, store, *count);
    pthread_mutex_unlock(&lock);
    return 0;
}

static int sender(const uint8_t *frame, size_t len) {
    (void)frame; (void)len;
    return 0;
}

int main(int argc, char **argv) {
    static char line[70000];
    static uint8_t frame[34000];
    packet_thread = pthread_self();
    bool link = argc > 1 && !strcmp(argv[1], "link");
    if (link) {
        mhi2_capture_link_enable(sender);
    } else {
        mhi2_capture_log_init();
        mhi2_capture_enable_subscription(sender);
        mhi2_cover_enable(reader);
    }
    while (fgets(line, sizeof(line), stdin)) {
        unsigned id, size, got;
        char path[1024];
        if (!strncmp(line, "msg ", 4)) {
            size_t n = 0;
            for (const char *p = line + 4; sscanf(p, "%2hhx", &frame[n]) == 1; p += 2) ++n;
            if (link) assert(mhi2_capture_link(MHI2_LINK_MESSAGE, frame, n));
            else mhi2_capture_driver_frame(frame, n, -1);
        } else if (!strncmp(line, "link ", 5)) {
            size_t n = 0;
            for (const char *p = line + 5; sscanf(p, "%2hhx", &frame[n]) == 1; p += 2) ++n;
            assert(mhi2_capture_link(MHI2_LINK_FILE, frame, n));
        } else if (sscanf(line, "file %u %u %u %1000s", &id, &size, &got, path) == 4) {
            FILE *f = fopen(path, "rb");
            assert(f && got <= sizeof(store));
            pthread_mutex_lock(&lock);
            announced = size;
            received = (uint32_t)fread(store, 1, got, f);
            pthread_mutex_unlock(&lock);
            fclose(f);
        } else break;
        puts("ok");
        fflush(stdout);
    }
    mhi2_capture_shutdown();
    return 0;
}
