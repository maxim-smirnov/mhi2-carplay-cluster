/* The real capture, tel_hook.c and bus with a stand-in for the driver's send function.
 * Commands on stdin, one per line:
 *   msg <hex>            a frame from the phone
 *   link <kind> <hex>    wireless (first argument "link"): the message as phone_link.c gives it
 *   identify <room> <hex>  the driver's Identify parameters and the room after them
 * Answers "ok", or the Identify parameters; every frame sent to the phone is "sent <hex>". */
#include "mhi2/capture.h"
#include <assert.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t packet_thread, send_thread;
static bool have_thread;

static void print_hex(const char *name, const uint8_t *data, size_t len) {
    pthread_mutex_lock(&lock);
    printf("%s ", name);
    for (size_t i = 0; i < len; ++i) printf("%02x", data[i]);
    puts("");
    fflush(stdout);
    pthread_mutex_unlock(&lock);
}

static int sender(const uint8_t *frame, size_t len) {
    assert(!pthread_equal(pthread_self(), packet_thread));
    if (!have_thread) { send_thread = pthread_self(); have_thread = true; }
    assert(pthread_equal(pthread_self(), send_thread)); /* the frame worker, never the bus */
    print_hex("sent", frame, len);
    return 0;
}

static size_t parse(const char *p, uint8_t *out) {
    size_t n = 0;
    for (; sscanf(p, "%2hhx", &out[n]) == 1; p += 2) ++n;
    return n;
}

int main(int argc, char **argv) {
    static char line[8192];
    static uint8_t data[4096];
    packet_thread = pthread_self();
    if (argc > 1 && !strcmp(argv[1], "link")) {
        mhi2_capture_link_enable(sender);
    } else {
        (void)argv;
        mhi2_capture_log_init();
        mhi2_capture_enable_subscription(sender);
    }
    while (fgets(line, sizeof(line), stdin)) {
        unsigned room, kind;
        int at;
        if (!strncmp(line, "msg ", 4)) {
            mhi2_capture_driver_frame(data, parse(line + 4, data), -1);
            print_hex("ok", NULL, 0);
        } else if (sscanf(line, "link %u %n", &kind, &at) == 1) {
            uint8_t result = (uint8_t)mhi2_capture_link(kind, data, parse(line + at, data));
            print_hex("ok", &result, 1);
        } else if (sscanf(line, "identify %u %n", &room, &at) == 1) {
            size_t n = parse(line + at, data);
            print_hex("identify", data, mhi2_capture_identify(data, n, n + room));
        } else break;
    }
    mhi2_capture_shutdown();
    return 0;
}
