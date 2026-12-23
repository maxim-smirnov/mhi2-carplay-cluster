/*
 * Hooks the stock iAP2 driver when mm-ipod loads it.
 *
 * Install before mm-ipod's iface_find() gets its driver entry points and
 * starts iAP2 workers. DT_SYMBOLIC prevents a link_handle_iap2pkt interposer;
 * mm-ipod itself imports dlopen through the PLT and has no DT_SYMBOLIC.
 * The source file on disk is never changed.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "capture.h"
#include "cover.h"
#include "driver_profile.h"
#include "../framework/iap2_protocol.h"
#include "../framework/logging.h"

#include <process.h>
#include <sys/dispatch.h>
#include <sys/elf.h>
#include <sys/mman.h>

#if !defined(__QNX__) || !defined(__arm__)
#error This detour is only for QNX 6.5 ARM32
#endif

DEFINE_LOG_MODULE(MHI2);

extern const uint8_t mhi2_trampoline_start[], mhi2_trampoline_end[];
extern const uint8_t mhi2_trampoline_callback[], mhi2_trampoline_resume[];
static void* (*g_real_dlopen)(const char*, int);
static pthread_once_t g_loader_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_install_lock = PTHREAD_MUTEX_INITIALIZER;
static void* g_pinned_driver;
static int (*g_identify_last)(void*, void*);
static int (*g_nowplay)(void*, const uint8_t*, uint32_t);

static void resolve_loader(void) {
    g_real_dlopen = (void* (*)(const char*, int))dlsym(RTLD_NEXT, "dlopen");
}

static const char* basename_of(const char* path) {
    const char* slash = path ? strrchr(path, '/') : NULL;
    return slash ? slash + 1 : path;
}

/* The TT wrapper runs the stock binary as mm-ipod.orig. */
static bool enabled_in_mm_ipod(void) {
    const char* enabled = getenv("MHI2_MM_IPOD_CAPTURE");
    const char* name = _cmdname(NULL);
    if (!enabled || strcmp(enabled, "1") || !name) return false;
    name = basename_of(name);
    return !strcmp(name, "mm-ipod") || !strcmp(name, "mm-ipod.orig");
}

/* ---------------- driver check ---------------- */

/* The loader supplies a mapped base. Bound every subsequent fingerprint
 * read by a file-backed RX PT_LOAD before reading code. */
static bool matches_driver(const uint8_t* base, const void* entry) {
    const Elf32_Ehdr* eh = (const Elf32_Ehdr*)base;
    if (memcmp(eh->e_ident, "\177ELF\1\1\1", 7) ||
        eh->e_type != ET_DYN || eh->e_machine != EM_ARM ||
        eh->e_phentsize != sizeof(Elf32_Phdr) ||
        eh->e_phnum == 0 || eh->e_phnum > 16 ||
        eh->e_phoff > 4096 - eh->e_phnum * sizeof(Elf32_Phdr) ||
        (const uint8_t*)entry != base + MHI2_ENTRY_VA)
        return false;
    const Elf32_Phdr* ph = (const Elf32_Phdr*)(base + eh->e_phoff);
    bool mapped = false;
    for (unsigned i = 0; i < eh->e_phnum; ++i) {
        if (ph[i].p_type == PT_LOAD && ph[i].p_flags == (PF_R | PF_X) &&
            ph[i].p_vaddr <= MHI2_TEXT_VA &&
            ph[i].p_filesz >= MHI2_TEXT_VA + MHI2_TEXT_SIZE - ph[i].p_vaddr)
            mapped = true;
    }
    return mapped && mhi2_crc32(base + MHI2_TEXT_VA, MHI2_TEXT_SIZE) == MHI2_TEXT_CRC32;
}

/* ---------------- driver callbacks ---------------- */

/* Called by the assembly with the driver's borrowed packet object, after
 * session-type and 0x4040 checks. This is ARM32 little endian, not a host ABI. */
static void capture_packet(const uint8_t* packet, const uint8_t* instance) {
    uint32_t address;
    uint16_t len;
    int saved_errno = errno;
    memcpy(&address, packet + 0x24, sizeof(address));
    memcpy(&len, packet + 0x28, sizeof(len));
    uint32_t flags;
    memcpy(&flags, instance + 0x5c, sizeof(flags));
    const uint8_t* frame = (const uint8_t*)(uintptr_t)address;
    if (!g_nowplay || len < 6 || read_be16(frame + 4) != IAP2_MSG_NOW_PLAYING_UPDATE)
        mhi2_capture_driver_frame(frame, len, flags & 1u);
    errno = saved_errno;
}

/* The driver's worker threads take packets in parallel. It forgets an artwork file whose
 * Setup it handles before the song that names the file, so nothing of ours may run between
 * the packet's arrival and the driver's own work. Same arguments and result as stock. */
static int now_playing(void* instance, const uint8_t* payload, uint32_t len) {
    int rc = g_nowplay(instance, payload, len);
    int saved_errno = errno;
    mhi2_capture_driver_frame(payload - 6, len + 6, -1);
    errno = saved_errno;
    return rc;
}

/* Last stock Identify builder; parameter lengths exclude the six-byte header.
 * Appending uses the stock packet's existing capacity and ownership. */
static int identify_last(void* instance, void* packet) {
    int rc = g_identify_last(instance, packet);
    if (rc == -1) return rc;
    int saved_errno = errno;
    uint8_t* p = packet;
    uint32_t buffer, payload, capacity, total;
    uint16_t len;
    memcpy(&buffer, p + 0x18, 4);
    memcpy(&total, p + 0x1c, 4);
    memcpy(&capacity, p + 0x20, 4);
    memcpy(&payload, p + 0x24, 4);
    memcpy(&len, p + 0x28, 2);
    if (buffer && capacity >= 16 && capacity <= UINT16_MAX &&
        buffer <= UINT32_MAX - capacity && payload == buffer + 9 &&
        len == total && len <= capacity - 16) {
        size_t next = mhi2_capture_identify((uint8_t*)(uintptr_t)payload + 6,
                                           len, capacity - 16);
        uint16_t updated = (uint16_t)next;
        total += (uint32_t)(next - len);
        memcpy(p + 0x28, &updated, 2);
        memcpy(p + 0x1c, &total, 4);
    }
    errno = saved_errno;
    return rc;
}

/* ---------------- installation ---------------- */

static bool requests_enabled(void) {
    static const char* const switches[] = {"MHI2_RGI_SUBSCRIBE", "MHI2_DEST_SHARE", "MHI2_VEHICLE_DATA",
                                           "MHI2_COVER_ART", "MHI2_CALLS"};
    for (size_t i = 0; i < sizeof(switches) / sizeof(switches[0]); ++i) {
        const char* value = getenv(switches[i]);
        if (value && !strcmp(value, "1")) return true;
    }
    return false;
}

static void install_subscription(const uint8_t* base, void* handle, size_t page_size) {
    bool enabled = requests_enabled();
    const char* device = getenv("MHI2_IAP2_DEVICE");
    if (!enabled || !device || strncmp(device, "/dev/ipod", 9)) return;
    uint32_t* table = dlsym(handle, "ident_info_funcs");
    if ((const uint8_t*)table != base + MHI2_IDENT_TABLE_VA) return;
    uintptr_t start = (uintptr_t)table / page_size * page_size;
    uintptr_t end = ((uintptr_t)(table + 48) + page_size - 1) / page_size * page_size;
    const Elf32_Ehdr* eh = (const Elf32_Ehdr*)base;
    const Elf32_Phdr* ph = (const Elf32_Phdr*)(base + eh->e_phoff);
    bool mapped = false;
    for (unsigned i = 0; i < eh->e_phnum; ++i)
        if (ph[i].p_type == PT_LOAD && ph[i].p_flags == (PF_R | PF_W) &&
            (uintptr_t)base + ph[i].p_vaddr <= start &&
            end - ((uintptr_t)base + ph[i].p_vaddr) <= ph[i].p_memsz)
            mapped = true;
    if (!mapped || table[46] != 0x18 || table[47] != (uintptr_t)base + MHI2_IDENT_LAST_VA)
        return;
    size_t span = end - start;
    void* copy = malloc(span);
    if (!copy) return;
    memcpy(copy, (void*)start, span);
    void* page = mmap((void*)start, span, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (page == MAP_FAILED) { free(copy); return; }
    memcpy(page, copy, span);
    free(copy);
    g_identify_last = (int (*)(void*, void*))(uintptr_t)table[47];
    mhi2_capture_enable_subscription(mhi2_transport_send);
    mhi2_cover_enable(mhi2_transport_artwork);
    table[47] = (uint32_t)(uintptr_t)identify_last;
    LOG_INFO(LOG_MODULE, "TT Identify additions and requests enabled");
}

/* Point the driver's call at now_playing(). A bl reaches 32 MB; out of reach the message is
 * captured before the driver handles it, like the others. The caller syncs the page. */
static void redirect_now_playing(const uint8_t* base, uint8_t* call) {
    intptr_t offset = (intptr_t)now_playing - ((intptr_t)call + 8);
    if (offset < -0x2000000 || offset > 0x1fffffc || (offset & 3)) {
        LOG_WARN(LOG_MODULE, "NowPlaying call out of reach");
        return;
    }
    uint32_t instruction = 0xeb000000u | (((uint32_t)offset >> 2) & 0xffffffu);
    g_nowplay = (int (*)(void*, const uint8_t*, uint32_t))(uintptr_t)(base + MHI2_NOWPLAY_VA);
    memcpy(call, &instruction, sizeof(instruction));
}

static int sync_code(void* page, size_t size) {
    /* QNX 6.5's documented code-modification path. Both modified mappings
     * below are anonymous, so no write can reach the on-disk driver. */
    return msync(page, size, MS_SYNC | MS_CACHE_ONLY | MS_INVALIDATE_ICACHE);
}

static void install_capture(void* handle, const char* filename, int mode) {
    Dl_info info;
    void* entry = dlsym(handle, "link_handle_iap2pkt");
    if (!entry || !dladdr(entry, &info) || !info.dli_fbase) return;
    const uint8_t* base = info.dli_fbase;
    if (!matches_driver(base, entry)) {
        LOG_WARN(LOG_MODULE, "Unsupported iAP2 driver; MU1339 text fingerprint differs, capture disabled");
        return;
    }
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) return;
    size_t template_size = (size_t)(mhi2_trampoline_end - mhi2_trampoline_start);
    if (template_size > (size_t)page_size) return;
    uint8_t* trampoline = mmap(NULL, (size_t)page_size, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANON, -1, 0);
    if (trampoline == MAP_FAILED) return;
    memcpy(trampoline, mhi2_trampoline_start, template_size);
    uint32_t callback = (uint32_t)(uintptr_t)capture_packet;
    uint32_t resume = (uint32_t)(uintptr_t)(base + MHI2_RESUME_VA);
    memcpy(trampoline + (mhi2_trampoline_callback - mhi2_trampoline_start), &callback, 4);
    memcpy(trampoline + (mhi2_trampoline_resume - mhi2_trampoline_start), &resume, 4);
    if (sync_code(trampoline, (size_t)page_size) ||
        mprotect(trampoline, (size_t)page_size, PROT_READ | PROT_EXEC)) {
        munmap(trampoline, (size_t)page_size);
        LOG_WARN(LOG_MODULE, "Cannot prepare executable capture trampoline errno=%d", errno);
        return;
    }

    /* Retain one driver reference for process lifetime. Its resume address
     * and the trampoline must stay valid even if iface cleanup calls dlclose.
     * Re-enter the real loader, never this interposer. */
    void* pin = g_real_dlopen(filename, mode);
    if (!pin) {
        munmap(trampoline, (size_t)page_size);
        return;
    }
    uint8_t* site = (uint8_t*)base + MHI2_CAPTURE_VA;
    uint8_t* unknown_id = (uint8_t*)base + MHI2_UNKNOWN_ID_VA; /* below the capture site */
    uintptr_t start = (uintptr_t)unknown_id / (uintptr_t)page_size * (uintptr_t)page_size;
    uintptr_t end = ((uintptr_t)base + MHI2_NOWPLAY_CALL_VA + 4 + (uintptr_t)page_size - 1) /
                    (uintptr_t)page_size * (uintptr_t)page_size;
    size_t span = (size_t)(end - start);
    if (start < (uintptr_t)base + MHI2_TEXT_VA ||
        end > (uintptr_t)base + MHI2_TEXT_VA + MHI2_TEXT_SIZE) {
        dlclose(pin);
        munmap(trampoline, (size_t)page_size);
        LOG_WARN(LOG_MODULE, "Capture pages are not wholly inside verified driver text");
        return;
    }

    /* Do not assume the loader's text mapping is private. Copy these verified
     * text-only pages to an anonymous mapping at the SAME virtual address.
     * No driver worker has started yet; all original instructions/literals
     * in the pages are restored before the initial dlopen returns. */
    uint8_t* copy = malloc(span);
    if (!copy) {
        dlclose(pin);
        munmap(trampoline, (size_t)page_size);
        return;
    }
    memcpy(copy, (const void*)start, span);
    void* private_page = mmap((void*)start, span, PROT_READ | PROT_WRITE | PROT_EXEC,
                              MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (private_page == MAP_FAILED) {
        free(copy);
        dlclose(pin);
        munmap(trampoline, (size_t)page_size);
        LOG_WARN(LOG_MODULE, "Cannot prepare private driver code page errno=%d", errno);
        return;
    }
    memcpy(private_page, copy, span);
    free(copy);

    uint32_t original[2];
    const uint32_t reject = MHI2_UNKNOWN_ID_OLD, accept = MHI2_UNKNOWN_ID_NEW;
    uint32_t branch[2] = {0xe51ff004u, (uint32_t)(uintptr_t)trampoline}; /* ldr pc,[pc,#-4] */
    if (memcmp(unknown_id, &reject, sizeof(reject))) {
        /* Cannot happen after the text checksum; leave the driver as it was. */
        LOG_WARN(LOG_MODULE, "Unexpected instruction at driver+0x%X, capture disabled", MHI2_UNKNOWN_ID_VA);
        if (mprotect((void*)start, span, PROT_READ | PROT_EXEC))
            LOG_ERROR(LOG_MODULE, "Cannot restore private driver page to RX errno=%d", errno);
        g_pinned_driver = pin;
        return;
    }
    uint8_t* nowplay_call = (uint8_t*)base + MHI2_NOWPLAY_CALL_VA;
    uint32_t original_call;
    memcpy(original, site, sizeof(original));
    memcpy(&original_call, nowplay_call, sizeof(original_call));
    memcpy(unknown_id, &accept, sizeof(accept));
    memcpy(site, branch, sizeof(branch));
    if (mhi2_cover_on()) redirect_now_playing(base, nowplay_call);
    if (sync_code((void*)start, span)) {
        memcpy(site, original, sizeof(original));
        memcpy(unknown_id, &reject, sizeof(reject));
        memcpy(nowplay_call, &original_call, sizeof(original_call));
        if (sync_code((void*)start, span))
            LOG_ERROR(LOG_MODULE, "Driver instruction-cache rollback failed errno=%d", errno);
        LOG_WARN(LOG_MODULE, "Capture code synchronization failed; restored original instructions");
    } else {
        LOG_INFO(LOG_MODULE, "MU1339 passive iAP2 capture installed at driver+0x%X", MHI2_CAPTURE_VA);
        install_subscription(base, handle, (size_t)page_size);
    }
    if (mprotect((void*)start, span, PROT_READ | PROT_EXEC))
        LOG_ERROR(LOG_MODULE, "Cannot restore private driver page to RX errno=%d", errno);
    /* Once code has been touched, keep both mappings alive even after a cache
     * error: an already-fetched jump must never land in unmapped memory. */
    g_pinned_driver = pin;
}

/* ---------------- interposers ---------------- */

HOOK_EXPORT void* dlopen(const char* filename, int mode) {
    pthread_once(&g_loader_once, resolve_loader);
    if (!g_real_dlopen) { errno = ENOSYS; return NULL; }
    void* handle = g_real_dlopen(filename, mode);
    int saved_errno = errno;
    if (handle && filename &&
        !strcmp(basename_of(filename), "ipod-drvr-iap2.so") && enabled_in_mm_ipod()) {
        pthread_mutex_lock(&g_install_lock);
        if (!g_pinned_driver) {
            mhi2_capture_log_init();
            install_capture(handle, filename, mode);
        }
        pthread_mutex_unlock(&g_install_lock);
    }
    errno = saved_errno;
    return handle;
}

/* transport.c opens mm-ipod's own node from inside mm-ipod. QNX skips a server's own
 * names when that server resolves a path, unless it attached them with this flag, and
 * the open fails with ENOENT. mm-ipod attaches /dev/ipod# before it loads the driver.
 * Our worker is not one of its server threads, so it cannot wait on itself. */
HOOK_EXPORT int resmgr_attach(dispatch_t* dpp, resmgr_attr_t* attr, const char* path,
                              enum _file_type type, unsigned flags,
                              const resmgr_connect_funcs_t* connect_funcs,
                              const resmgr_io_funcs_t* io_funcs, RESMGR_HANDLE_T* handle) {
    static int (*real)(dispatch_t*, resmgr_attr_t*, const char*, enum _file_type, unsigned,
                       const resmgr_connect_funcs_t*, const resmgr_io_funcs_t*,
                       RESMGR_HANDLE_T*);
    if (!real) *(void**)&real = dlsym(RTLD_NEXT, "resmgr_attach");
    if (!real) { errno = ENOSYS; return -1; }
    if (path && !strncmp(path, "/dev/ipod", 9) && requests_enabled() && enabled_in_mm_ipod())
        flags |= _RESMGR_FLAG_SELF;
    return real(dpp, attr, path, type, flags, connect_funcs, io_funcs, handle);
}
