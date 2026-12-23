/* The two pictures of the TT's touchpad cursor: in bounds, centred, premultiplied, different. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../hook/framework/bus.h"

/* cursor_overlay.c's MHI2Q half needs these to link; nothing here calls them. */
void bus_set_sticky(uint16_t type, bool sticky) { (void)type; (void)sticky; }
hook_result_t bus_on(uint16_t type, bus_handler_t h, void *ctx) { (void)type; (void)h; (void)ctx; return HOOK_OK; }
void bus_off(uint16_t type) { (void)type; }
hook_result_t bus_send(uint16_t type, uint8_t flags, const uint8_t *p, uint32_t len) {
    (void)type; (void)flags; (void)p; (void)len; return HOOK_OK;
}

#ifdef __APPLE__            /* macOS has no such call */
#include <pthread.h>
#include <time.h>
static int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t c) { (void)a; (void)c; return 0; }
#endif

#include "../hook/touch_cursor/cursor_overlay.c"
#define TOUCH_CURSOR_TESTING
#include "../maneuver_render/touch_cursor.c"

int main(void) {
    uint8_t *p = malloc(FRAMES * FRAME_BYTES);   /* exact size: ASan sees any overrun */
    memset(p, 0xff, FRAMES * FRAME_BYTES);
    draw_pictures(p);
    for (int f = 0; f < FRAMES; f++) {
        const uint8_t *q = p + f * FRAME_BYTES;
        long n = 0, sx = 0, sy = 0;
        for (int y = 0; y < CURSOR_CANVAS_H; y++)
            for (int x = 0; x < CURSOR_CANVAS_W; x++) {
                const uint8_t *c = q + (y * CURSOR_CANVAS_W + x) * 4;
                assert(c[0] <= c[3] && c[1] <= c[3] && c[2] <= c[3]);
                if (c[3] < 128) continue;
                n++; sx += x; sy += y;
            }
        assert(n > 200 && n < 2000);
        assert(labs(sx / n - CURSOR_CANVAS_W / 2) <= 1 && labs(sy / n - CURSOR_CANVAS_H / 2) <= 1);
        assert(q[3] == 0);
    }
    assert(memcmp(p, p + FRAME_BYTES, FRAME_BYTES) != 0);
    free(p);
    puts("TT cursor pictures PASS");
    return 0;
}
