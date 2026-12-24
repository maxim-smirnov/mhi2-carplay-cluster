/*
 * The modules of the TT's dio_manager preload, and stand-ins for what it leaves out.
 *
 * Pairing, the encrypted session, the picture, the controls and sound are here. The other
 * features read iAP2: phone_link.c loads the library mm-ipod gets on a cable (capture.c), which
 * also owns the bus to Java.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "../framework/bus.h"
#include "../framework/hook_framework.h"
#include "../wireless/audio_stream.h"
#include "../wireless/wireless_hook.h"

const hook_module_def_t* const hook_module_table[] = {&wireless_module_def};
const size_t hook_module_table_count = 1;

hook_result_t bus_init(void) { return HOOK_OK; }
void bus_shutdown(void) {}

/* The build renames the full list in audio_codec.c. On a cable the TT's receiver takes 48 kHz
 * stereo for music and 16 kHz for voice, so nothing else is offered here. Voice has to be 16 kHz:
 * CAudioInputThread reads the microphone at 48 kHz and keeps every third sample, whatever the
 * stream asked for. */
uint64_t cp_audio_codec_formats_all(void);
uint64_t cp_audio_codec_formats(void) {
    return cp_audio_codec_formats_all() & (CP_AUDIO_AAC_48K | CP_AUDIO_OPUS_16K);
}

/* The receiver asks for the PCM layout of a stream format. The stock answer for AAC and Opus
 * describes the packets; audio_stream.c hands it decoded sound. */
HOOK_EXPORT uint32_t AirPlayAudioFormatToASBD(uint64_t format, uint32_t* asbd, uint32_t* bits) {
    static uint32_t (*real)(uint64_t, uint32_t*, uint32_t*);
    if (cp_wireless_audio_asbd(format, asbd, bits)) return 0;
    if (!real) real = dlsym(RTLD_NEXT, "AirPlayAudioFormatToASBD");
    return real ? real(format, asbd, bits) : (uint32_t)-6735; /* kUnsupportedErr */
}
