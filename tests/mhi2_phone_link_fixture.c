/* The real phone_link.c and phone_status.c, without the receiver around them.
 * Commands on stdin, one per line; every answer is one line:
 *   reset
 *   input <hex>          payload of an IAP2 request: "1" or "0"
 *   song <hex>           a NowPlayingUpdate
 *   poll <ack>           "<number> <hex>"
 *   connect <0|1>        what dio_manager gets: "1" for the stand-in, 0 the wireless mode off
 *   gps <sentence> */
#include "mhi2/phone_link.h"
#include "mhi2/receiver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool wireless = true;
bool receiver_enabled(void) { return wireless; }

void* iap2_connect(const char* device, int flags);
int iap2_disconnect(void* driver);
int iap2_gps_data_send(void* driver, const char* sentence);

static size_t parse(const char* p, uint8_t* out) {
    size_t n = 0;
    for (; sscanf(p, "%2hhx", &out[n]) == 1; p += 2) ++n;
    return n;
}

int main(void) {
    static char line[40000];
    static uint8_t data[20000];
    void* driver = NULL;
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\n")] = 0;
        char* arg = strchr(line, ' ');
        arg = arg ? arg + 1 : line + strlen(line);
        if (!strncmp(line, "input ", 6)) {
            /* a copy of the exact size, for the address sanitizer */
            size_t n = parse(arg, data);
            uint8_t* copy = malloc(n ? n : 1);
            memcpy(copy, data, n);
            printf("%d\n", phone_link_input(copy, n));
            free(copy);
        } else if (!strncmp(line, "song ", 5)) {
            printf("%d\n", phone_link_song(data, parse(arg, data)));
        } else if (!strncmp(line, "poll ", 5)) {
            uint32_t number = 0;
            int n = phone_link_output((uint32_t)strtoul(arg, NULL, 10), &number, data, sizeof(data));
            printf("%d ", n < 0 ? -1 : (int)number);
            for (int i = 0; i < n; ++i) printf("%02x", data[i]);
            puts("");
        } else if (!strncmp(line, "connect ", 8)) {
            wireless = atoi(arg);
            void* got = iap2_connect("/dev/ipod0", 0);
            if (wireless) driver = got;
            printf("%d %d\n", got != NULL, phone_link_connected());
        } else if (!strncmp(line, "disconnect", 10)) {
            int rc = iap2_disconnect(driver);
            printf("%d %d\n", rc, phone_link_connected());
        } else if (!strncmp(line, "gps ", 4)) {
            printf("%d\n", iap2_gps_data_send(driver, arg));
        } else if (!strncmp(line, "reset", 5)) {
            phone_link_reset();
            puts("ok");
        } else return 1;
        fflush(stdout);
    }
    return 0;
}
