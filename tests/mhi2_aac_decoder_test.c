/* The TT's AAC decoder behind the wireless audio queue. Input: packets as length (2 bytes,
 * big-endian) + data, and the same stream decoded by ffmpeg. See test_mhi2_aac.py. */
#include "../hook/wireless/audio_queue.h"
#include "../hook/audio/apac_bridge.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FRAME 1024u
#define MS UINT64_C(1000000)
#define LATENCY 250u
#define LOST 60u /* this packet never arrives */

const spa_apac_codec_api_t* spa_aac_codec_api(void);

static uint8_t* load(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    *size = (size_t)ftell(f);
    rewind(f);
    uint8_t* data = malloc(*size + 1);
    assert(data && fread(data, 1, *size, f) == *size);
    fclose(f);
    return data;
}

static double snr(const int16_t* reference, const int16_t* pcm, size_t samples) {
    double signal = 0, noise = 0;
    for (size_t i = 0; i < samples; ++i) {
        double difference = (double)reference[i] - pcm[i];
        signal += (double)reference[i] * reference[i];
        noise += difference * difference;
    }
    assert(signal > 0);
    return 10 * log10(signal / (noise + 1e-9));
}

static void refuses_bad_input(void) {
    const spa_apac_codec_api_t* api = spa_aac_codec_api();
    static const uint8_t good[4] = {5, 2, 0x11, 0x90}, eld[4] = {5, 2, 0xf8, 0x00},
                         mono[4] = {5, 2, 0x11, 0x88};
    spa_apac_decoder_t* d;
    uint32_t channels, length, rate, frames = 7;
    int16_t pcm[2 * FRAME];
    uint8_t noise[700];
    assert(api->create(eld, 4, &d, &channels, &length, &rate) && !d);
    assert(api->create(mono, 4, &d, &channels, &length, &rate) && !d);
    assert(api->create(good, 3, &d, &channels, &length, &rate) && !d);
    assert(!api->create(good, 4, &d, &channels, &length, &rate) && d);
    assert(channels == 2 && length == FRAME && rate == 48000);
    srand(1);
    for (unsigned n = 0; n < 3000; ++n) { /* damaged packets must not break anything */
        size_t size = 1 + (size_t)rand() % sizeof(noise);
        for (size_t i = 0; i < size; ++i) noise[i] = (uint8_t)rand();
        if (n & 1) noise[0] = 0x21; /* a stereo element, as in a real packet */
        if (api->decodeS16(d, noise, size, pcm, 2 * FRAME, &frames)) api->reset(d);
        assert(frames <= FRAME);
    }
    api->destroy(d);
}

int main(int argc, char** argv) {
    size_t size, reference_size, at = 0;
    unsigned count = 0;
    assert(argc == 3);
    uint8_t* packets = load(argv[1], &size);
    int16_t* reference = (int16_t*)load(argv[2], &reference_size);
    static struct { const uint8_t* data; unsigned length; } au[600];
    while (at + 2 <= size && count < 600) {
        au[count].length = (unsigned)packets[at] << 8 | packets[at + 1];
        au[count++].data = packets + at + 2;
        at += 2 + au[count - 1].length;
    }
    assert(count > 150 && reference_size >= (size_t)count * FRAME * 4);

    refuses_bad_input();

    cp_audio_queue* queue = cp_audio_queue_create(CP_AUDIO_AAC_48K, LATENCY);
    assert(queue && !cp_audio_queue_create(CP_AUDIO_AAC_48K << 10, LATENCY));
    const uint32_t first = 0xffffc000u; /* the timestamp wraps inside the stream */
    int16_t* out = calloc(count * FRAME * 2, sizeof(*out));
    unsigned played = 0, next = 0;
    uint64_t now = 1000 * MS, step = (uint64_t)FRAME * 1000 * MS / 48000;
    /* Every pair arrives swapped, one packet is lost; reading starts after the latency. */
    clock_t begin = clock();
    for (unsigned tick = 0; played < count; ++tick, now += step) {
        for (unsigned k = 0; k < 2 && !(tick & 1); ++k) {
            unsigned n = next + (1 - k);
            if (n < count && n != LOST)
                assert(!cp_audio_queue_put(queue, first + n * FRAME, au[n].data, au[n].length, now));
        }
        if (!(tick & 1)) next += 2;
        if (now < 1000 * MS + LATENCY * MS + 1) continue;
        assert(!cp_audio_queue_read(queue, out + played * FRAME * 2, FRAME * 2, now));
        ++played;
    }
    double seconds = (double)(clock() - begin) / CLOCKS_PER_SEC;

    /* Packet n is heard at n * FRAME. The first one, the lost one and the one after it (half of
     * its overlap is missing) are not compared. */
    double before = snr(reference + 2 * 2 * FRAME, out + 2 * 2 * FRAME, (LOST - 2) * 2 * FRAME);
    double after = snr(reference + (LOST + 2) * 2 * FRAME, out + (LOST + 2) * 2 * FRAME,
                       (count - LOST - 4) * 2 * FRAME);
    struct cp_audio_queue_stats stats;
    cp_audio_queue_get_stats(queue, &stats);
    if (before < 60 || after < 60 || stats.resets || stats.gap_frames != FRAME * 2) {
        fprintf(stderr, "snr %.1f / %.1f dB, resets %u, gap %u\n", before, after, stats.resets,
                stats.gap_frames);
        return 1;
    }
    cp_audio_queue_destroy(queue);
    printf("%u packets, %.0f dB, %.0fx real time\n", count, before < after ? before : after,
           count * FRAME / 48000.0 / seconds);
    free(out); free(packets); free(reference);
    return 0;
}
