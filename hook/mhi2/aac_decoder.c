/*
 * AAC-LC decoder for music over Wi-Fi on the TT.
 *
 * The MHI2Q decodes it with Cinemo (hook/audio/aac_bridge.c). The TT has no such library, so
 * FAAD2 stands behind the same function table and hook/wireless/audio_codec.c needs no change.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "../audio/apac_bridge.h"

#include <neaacdec.h>
#include <stdlib.h>
#include <string.h>

#define CHANNELS 2u

struct spa_apac_decoder {
    NeAACDecHandle faad;
};

static void aac_destroy(spa_apac_decoder_t* d) {
    if (!d) return;
    if (d->faad) NeAACDecClose(d->faad);
    free(d);
}

/* audio_codec.c passes a bare DecoderSpecificInfo: tag 5, length 2, AudioSpecificConfig. */
static int aac_create(const uint8_t* cookie, size_t length, spa_apac_decoder_t** out,
                      uint32_t* channels, uint32_t* frame_length, uint32_t* sample_rate) {
    unsigned char config[2], found_channels = 0;
    unsigned long found_rate = 0;
    if (!cookie || !out || !channels || !frame_length || !sample_rate) return SPA_APAC_ERR_ARGS;
    *out = NULL;
    if (length != 4 || cookie[0] != 5 || cookie[1] != 2) return SPA_APAC_ERR_COOKIE;
    if (cookie[2] >> 3 != 2) return SPA_APAC_ERR_CONFIG; /* AAC-LC only */
    memcpy(config, cookie + 2, sizeof(config));

    spa_apac_decoder_t* d = calloc(1, sizeof(*d));
    if (!d) return SPA_APAC_ERR_NO_MEMORY;
    d->faad = NeAACDecOpen();
    NeAACDecConfigurationPtr settings = d->faad ? NeAACDecGetCurrentConfiguration(d->faad) : NULL;
    if (settings) {
        settings->defObjectType = LC;
        settings->outputFormat = FAAD_FMT_16BIT;
        settings->downMatrix = 0;
        settings->dontUpSampleImplicitSBR = 1;
    }
    if (!settings || !NeAACDecSetConfiguration(d->faad, settings) ||
        NeAACDecInit2(d->faad, config, sizeof(config), &found_rate, &found_channels)) {
        aac_destroy(d);
        return SPA_APAC_ERR_INIT;
    }
    if (found_channels != CHANNELS) {
        aac_destroy(d);
        return SPA_APAC_ERR_CHANNELS;
    }
    *channels = found_channels;
    *frame_length = SPA_APAC_FRAME_LENGTH;
    *sample_rate = (uint32_t)found_rate;
    *out = d;
    return SPA_APAC_OK;
}

/* The first packet after a start or a reset gives no sound: its half of the overlap is missing. */
static void aac_reset(spa_apac_decoder_t* d) {
    if (d) NeAACDecPostSeekReset(d->faad, 0);
}

static int aac_decode_s16(spa_apac_decoder_t* d, const uint8_t* packet, size_t length,
                          int16_t* out, size_t capacity, uint32_t* frames) {
    NeAACDecFrameInfo info;
    if (!d || !out || !frames) return SPA_APAC_ERR_ARGS;
    *frames = 0;
    if (!length) {
        aac_reset(d);
        return SPA_APAC_OK;
    }
    if (!packet) return SPA_APAC_ERR_ARGS;
    memset(&info, 0, sizeof(info));
    const int16_t* pcm = NeAACDecDecode(d->faad, &info, (unsigned char*)packet,
                                        (unsigned long)length);
    if (info.error || (info.samples && (!pcm || info.channels != CHANNELS)))
        return SPA_APAC_ERR_DECODE;
    if (info.samples > capacity) return SPA_APAC_ERR_OUTPUT_SPACE;
    if (info.samples) memcpy(out, pcm, info.samples * sizeof(*out));
    *frames = (uint32_t)(info.samples / CHANNELS);
    return SPA_APAC_OK;
}

const spa_apac_codec_api_t* spa_aac_codec_api(void) {
    static const spa_apac_codec_api_t api = {
        .structSize = sizeof(spa_apac_codec_api_t),
        .abiVersion = SPA_APAC_CODEC_ABI_VERSION,
        .create = aac_create,
        .decodeS16 = aac_decode_s16,
        .reset = aac_reset,
        .destroy = aac_destroy,
    };
    return &api;
}
