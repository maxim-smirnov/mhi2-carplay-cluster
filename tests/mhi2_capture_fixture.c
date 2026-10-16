/* Process boundary for test_mhi2_capture.py. Uses the real parser and TCP bus,
 * with ASan/UBSan enabled; no mocked bus publisher or copied parser functions. */
#include "mhi2/capture.h"
#include "mhi2/driver_profile.h"
#include <assert.h>

int main(void) {
    assert(mhi2_crc32((const uint8_t *)"123456789", 9) == 0xcbf43926u);
    char line[2 * UINT16_MAX + 4];
    uint8_t packet[UINT16_MAX];
    setvbuf(stdout, NULL, _IONBF, 0);
    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] == 'q') break;
        size_t len = strcspn(line, "\r\n") / 2;
        for (size_t i = 0; i < len; ++i) {
            unsigned byte;
            if (sscanf(line + 2 * i, "%2x", &byte) != 1) return 2;
            packet[i] = (uint8_t)byte;
        }
        carplay_on_iap2_msg(packet, len);
        puts("ok");
    }
    mhi2_capture_shutdown();
    return 0;
}
