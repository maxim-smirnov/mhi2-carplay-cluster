/*
 * The modules of the TT's dio_manager preload, and stand-ins for what it leaves out.
 *
 * Only pairing, the encrypted session, the picture and the controls are here. The other
 * features read iAP2 in mm-ipod (capture.c), which also owns the bus to Java, and sound
 * needs the TT's own output path, so the phone is not offered any wireless audio format.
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

int cp_wireless_audio_enabled(void) { return 0; }
uint64_t cp_audio_codec_formats(void) { return 0; }

int cp_wireless_audio_receive(void* jitter, uint32_t timestamp, const void* au, size_t length) {
    (void)jitter; (void)timestamp; (void)au; (void)length;
    return -1;
}

int cp_wireless_audio_encode(void* jitter, uint32_t timestamp, const uint8_t* pcm, size_t length,
                             cp_audio_emit emit, void* context) {
    (void)jitter; (void)timestamp; (void)pcm; (void)length; (void)emit; (void)context;
    return -1;
}
