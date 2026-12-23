/*
 * The zlib calls of coverart_hook.c, passed on to the unit's libz when the first cover is packed.
 *
 * A linked libz would be loaded with this library on every phone plug, and mm-ipod could not
 * start on a unit where the loader does not find it. Here only the cover would be missing.
 * The SDK's static libz is not position independent.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "../framework/common.h"
#include "../framework/logging.h"

#include <dlfcn.h>
#include <zlib.h>

DEFINE_LOG_MODULE(TT_COVER);

#define LIBZ        "libz.so.2"
#define LIBZ_PATH   "/mnt/app/armle/usr/lib/" LIBZ

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static int (*g_compress2)(Bytef*, uLongf*, const Bytef*, uLong, int);
static uLong (*g_bound)(uLong);
static uLong (*g_crc32)(uLong, const Bytef*, uInt);

static void load(void) {
    void* library = dlopen(LIBZ, RTLD_NOW);
    if (!library) library = dlopen(LIBZ_PATH, RTLD_NOW);
    if (library) {
        g_bound = (uLong (*)(uLong))dlsym(library, "compressBound");
        g_crc32 = (uLong (*)(uLong, const Bytef*, uInt))dlsym(library, "crc32");
        if (g_bound && g_crc32)
            g_compress2 = (int (*)(Bytef*, uLongf*, const Bytef*, uLong, int))dlsym(library, "compress2");
    }
    if (!g_compress2) LOG_ERROR(LOG_MODULE, "TT cover: no zlib, covers stay off");
}

uLong ZEXPORT crc32(uLong crc, const Bytef* data, uInt len) {
    pthread_once(&g_once, load);
    return g_compress2 ? g_crc32(crc, data, len) : 0;
}

uLong ZEXPORT compressBound(uLong len) {
    pthread_once(&g_once, load);
    return g_compress2 ? g_bound(len) : 1;
}

int ZEXPORT compress2(Bytef* out, uLongf* out_len, const Bytef* data, uLong len, int level) {
    pthread_once(&g_once, load);
    return g_compress2 ? g_compress2(out, out_len, data, len, level) : Z_MEM_ERROR;
}
