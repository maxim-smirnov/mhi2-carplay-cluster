/*
 * Starts and stops the TT's own CarPlay receiver for a phone on the hotspot.
 *
 * On a cable the Smartphone Integrator starts dio_manager and tells the HMI about the
 * phone; the HMI then sends startService with the screen, the controls and the first modes,
 * and that opens the receiver. Over Wi-Fi only the Integrator's part is missing. The
 * wireless daemon asks for the receiver on 127.0.0.1:57343 with the messages in
 * wireless/receiver_bridge/protocol.h; TtWireless.java sees that here and shows the phone
 * to the HMI, and START is answered once its startService has opened the receiver. It is
 * active only for CARPLAY_DIO_OWNER_MODE=wireless and only for the dio_manager in
 * receiver_profile.h; in any other process every function here passes straight through.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include "receiver.h"

#include "phone_link.h"
#include "phone_status.h"
#include "receiver_profile.h"
#include "../framework/hook_framework.h"
#include "../framework/logging.h"
#include "../../wireless/receiver_bridge/protocol.h"
#include "../../wireless/receiver_bridge/listener_policy.h"

#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/elf.h>
#include <time.h>

#if !defined(__QNX__) || !defined(__arm__)
#error This receiver control is only for QNX 6.5 ARM32
#endif

DEFINE_LOG_MODULE(MHI2RX);

#define CONTROL_PORT 57343
#define AIRPLAY_PORT 5000
#define WIFI_INTERFACE "uap0"
#define NET_INTERFACE_INACTIVE 1u    /* kNetInterfaceFlag_Inactive */
#define START_WAIT_STEPS 100         /* 0.1 s each; the daemon gives up after 12 s, then repeats */
#define WANTED_SECONDS 15            /* a START counts this long, until the daemon's next one */
#define CLIENTS 4
#define SESSION_FILE "/tmp/carplay_wireless_session"
#define MESSAGE_MAX 8192
#define REPLY_MAX 512

int carplay_wireless_receiver_ready(void);
int carplay_wireless_receiver_control(void* server, unsigned operation);
int carplay_wireless_copy_pairing_identity(char* id, size_t capacity, uint8_t* pk);

static pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER; /* start and stop */
static pthread_mutex_t g_seen_lock = PTHREAD_MUTEX_INITIALIZER;  /* what dio published */
static uint8_t* volatile g_manager;
static uint8_t* g_new_manager; /* allocated, constructor not finished yet */
static void* g_server;
static char g_identity[MHI2Q_RBR_ID_MAX + 1];
static unsigned g_registrations;
static unsigned g_old_registrations; /* before the last stop */
static bool g_stopped;
static volatile bool g_active;
static volatile time_t g_wanted_until;
static uint32_t g_generation;

/* ---------------- which process, which dio_manager ---------------- */

static bool text_mapped(uint32_t address) {
    const Elf32_Ehdr* eh = (const Elf32_Ehdr*)RX_IMAGE_BASE;
    const Elf32_Phdr* ph = (const Elf32_Phdr*)(RX_IMAGE_BASE + eh->e_phoff);
    for (unsigned i = 0; i < eh->e_phnum; ++i)
        if (ph[i].p_type == PT_LOAD && (ph[i].p_flags & PF_X) && address >= ph[i].p_vaddr &&
            address - ph[i].p_vaddr <= ph[i].p_filesz - 4)
            return true;
    return false;
}

static bool known_dio_manager(void) {
    const Elf32_Ehdr* eh = (const Elf32_Ehdr*)RX_IMAGE_BASE;
    if (memcmp(eh->e_ident, "\177ELF\1\1\1", 7) || eh->e_type != ET_EXEC ||
        eh->e_machine != EM_ARM || eh->e_phentsize != sizeof(Elf32_Phdr) ||
        eh->e_phnum == 0 || eh->e_phnum > 16 || eh->e_phoff > 1024)
        return false;
    for (size_t i = 0; i < sizeof(RX_CODE) / sizeof(RX_CODE[0]); ++i)
        if (!text_mapped(RX_CODE[i].address) ||
            *(const uint32_t*)(uintptr_t)RX_CODE[i].address != RX_CODE[i].word)
            return false;
    return true;
}

static bool g_enabled;
static pthread_once_t g_enabled_once = PTHREAD_ONCE_INIT;

static void decide(void) {
    extern char* __progname;
    const char* mode = getenv("CARPLAY_DIO_OWNER_MODE");
    if (!mode || strcmp(mode, "wireless") || !__progname || strcmp(__progname, "dio_manager"))
        return;
    g_enabled = known_dio_manager();
    if (!g_enabled)
        fprintf(stderr, "[mhi2-receiver] unknown dio_manager, wireless CarPlay stays off\n");
}

bool receiver_enabled(void) {
    pthread_once(&g_enabled_once, decide);
    return g_enabled;
}

/* ---------------- control requests ---------------- */

static bool info_answers(void) {
    static const char request[] =
        "GET /info HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    struct sockaddr_in to = {0};
    struct timeval limit = {3, 0};
    char reply[12];
    size_t used = 0;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(AIRPLAY_PORT);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    if (!connect(fd, (struct sockaddr*)&to, sizeof(to)) &&
        write(fd, request, sizeof(request) - 1) == (ssize_t)sizeof(request) - 1) {
        while (used < sizeof(reply)) {
            ssize_t n = read(fd, reply + used, sizeof(reply) - used);
            if (n <= 0) break;
            used += (size_t)n;
        }
    }
    close(fd);
    return used == sizeof(reply) && !memcmp(reply, "HTTP/1.1 200", sizeof(reply));
}

static unsigned registrations(void) {
    pthread_mutex_lock(&g_seen_lock);
    unsigned count = g_registrations;
    pthread_mutex_unlock(&g_seen_lock);
    return count;
}

static void* server(void) {
    pthread_mutex_lock(&g_seen_lock);
    void* value = g_server;
    pthread_mutex_unlock(&g_seen_lock);
    return value;
}

static time_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec;
}

/* startService() fills in the screen size. */
static bool hmi_started(void) {
    const volatile uint32_t* size = (const volatile uint32_t*)(g_manager + RX_MANAGER_SIZE_PX);
    return size[0] && size[1];
}

static int resume(void* airplay) {
    void* (*make)(void*, const char*, unsigned) = dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
    int (*control)(void*, unsigned, void*, void*, void*, void*) =
        dlsym(RTLD_DEFAULT, "AirPlayReceiverServerControl");
    void (*release)(void*) = dlsym(RTLD_DEFAULT, "CFRelease");
    if (!make || !control || !release || carplay_wireless_receiver_control(airplay, 2)) return -1;
    void* command = make(NULL, "startServer", 0x08000100u);
    if (!command) return -1;
    int result = control(airplay, 1, command, NULL, NULL, NULL);
    release(command);
    return result;
}

/* On a cable the driver's node appears and dio_manager connects to it; that also makes it read
 * the phone's status files. Over Wi-Fi no node appears, so ask for the connection here.
 *
 * dio_manager first asks whether the phone may run EXLAP, and refuses while the smartphone
 * integrator has not told it. The integrator only does that for a receiver it started itself,
 * for a phone on the cable. Its part is empty here, so for this one call there is an answer: no
 * EXLAP.
 * On a cable CarPlay follows at once, and dio_manager ends itself when it has not started after 6
 * seconds. Here the phone may still have to join the hotspot, so that timer is taken away; the
 * daemon has a time limit of its own. */
static void connect_phone_link(void) {
    static uint32_t none[8];
    static time_t asked;
    if (phone_link_connected() || (asked && now() - asked < 5)) return;
    asked = now();
    phone_status_open();
    *(void**)(g_manager + RX_MANAGER_START_TIMER) = NULL;
    void** si = (void**)(g_manager + RX_MANAGER_SI);
    void** answer = (void**)(g_manager + RX_MANAGER_SI_ANSWER);
    if (*answer) {
        ((int (*)(void*))(uintptr_t)RX_IAP2_CONNECT)(g_manager);
        return;
    }
    void* had = *si;
    if (!had) *si = none;
    *answer = none;
    ((int (*)(void*))(uintptr_t)RX_IAP2_CONNECT)(g_manager);
    *answer = NULL;
    *si = had;
}

/* For wireless-start.sh, which must not restart anything during a session. */
static void mark_session(bool on) {
    if (!on) {
        unlink(SESSION_FILE);
        return;
    }
    int fd = open(SESSION_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) close(fd);
}

static uint8_t start(uint32_t generation) {
    if (g_active) {
        /* Asked again. The unit can be too busy to answer /info in time, for example while the
         * HMI opens the CarPlay screen, and that must not end a running session. */
        if (g_generation != generation) return MHI2Q_RBR_BUSY;
        return carplay_wireless_receiver_control(server(), 4) > 0 || info_answers()
                   ? MHI2Q_RBR_OK : MHI2Q_RBR_NOT_READY;
    }
    if (!g_manager || !if_nametoindex(WIFI_INTERFACE)) return MHI2Q_RBR_NOT_READY;
    if (g_wanted_until < now()) LOG_INFO(LOG_MODULE, "a phone wants CarPlay, waiting for the HMI");
    g_wanted_until = now() + WANTED_SECONDS;
    for (int i = 0; i < START_WAIT_STEPS; ++i, usleep(100000)) {
        if (!hmi_started()) continue;
        if (g_stopped) {
            if (!server() || resume(server())) return MHI2Q_RBR_NOT_READY;
            g_stopped = false;
        }
        if (carplay_wireless_receiver_ready() && registrations() > g_old_registrations &&
            info_answers()) {
            g_generation = generation;
            phone_link_reset();
            g_active = true;
            mark_session(true);
            connect_phone_link();
            LOG_INFO(LOG_MODULE, "receiver ready");
            return MHI2Q_RBR_OK;
        }
    }
    LOG_WARN(LOG_MODULE, "receiver not ready (HMI %d, server %d, hook %d, announced %u)",
             hmi_started(), server() != NULL, carplay_wireless_receiver_ready(), registrations());
    return MHI2Q_RBR_NOT_READY;
}

/* Closes the listener only while no phone is connected. The next START waits for a new
 * startService again. */
static uint8_t stop(void) {
    int busy = server() ? carplay_wireless_receiver_control(server(), 1) : 0;
    if (busy) return busy > 0 ? MHI2Q_RBR_BUSY : MHI2Q_RBR_NOT_READY;
    if (server()) {
        g_stopped = true;
        g_old_registrations = registrations();
        memset(g_manager + RX_MANAGER_SIZE_PX, 0, 2 * sizeof(uint32_t));
    }
    g_active = false;
    mark_session(false);
    g_wanted_until = 0;
    return MHI2Q_RBR_OK;
}

static uint8_t identity(char out[MHI2Q_RBR_ID_MAX + 1]) {
    char stored[MHI2Q_RBR_ID_MAX + 1] = {0};
    if (carplay_wireless_copy_pairing_identity(stored, sizeof(stored), NULL))
        return MHI2Q_RBR_NOT_READY;
    pthread_mutex_lock(&g_seen_lock);
    bool same = stored[0] && !strcmp(stored, g_identity);
    pthread_mutex_unlock(&g_seen_lock);
    if (!same) return MHI2Q_RBR_NOT_READY;
    strcpy(out, stored);
    return MHI2Q_RBR_OK;
}

static bool transfer(int fd, uint8_t* bytes, size_t length, bool out) {
    while (length) {
        ssize_t n = out ? write(fd, bytes, length) : read(fd, bytes, length);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        bytes += n;
        length -= (size_t)n;
    }
    return true;
}

/* The phone's messages and the answers. Not held up by a START either. */
static uint8_t phone_messages(int fd, uint8_t operation, uint8_t* reply, size_t* reply_len) {
    uint8_t head[4], payload[MESSAGE_MAX];
    if (operation == MHI2Q_RBR_IAP2_POLL) {
        uint32_t number = 0;
        if (!transfer(fd, head, 4, false)) return MHI2Q_RBR_BAD_REQUEST;
        if (!g_active) return MHI2Q_RBR_NOT_READY;
        int n = phone_link_output((uint32_t)head[0] | (uint32_t)head[1] << 8 | (uint32_t)head[2] << 16 |
                                      (uint32_t)head[3] << 24, &number, reply + 6, REPLY_MAX);
        if (n < 0) return MHI2Q_RBR_BAD_REQUEST;
        for (int i = 0; i < 4; ++i) reply[i] = (uint8_t)(number >> (8 * i));
        reply[4] = (uint8_t)n;
        reply[5] = (uint8_t)(n >> 8);
        *reply_len = 6 + (size_t)n;
        return MHI2Q_RBR_OK;
    }
    if (!transfer(fd, head, 2, false)) return MHI2Q_RBR_BAD_REQUEST;
    size_t length = (size_t)(head[0] | head[1] << 8);
    if (length > sizeof(payload) || !transfer(fd, payload, length, false)) return MHI2Q_RBR_BAD_REQUEST;
    if (!g_active) return MHI2Q_RBR_NOT_READY;
    bool taken = operation == MHI2Q_RBR_IAP2 ? phone_link_input(payload, length)
                                             : phone_link_song(payload, length);
    return taken ? MHI2Q_RBR_OK : MHI2Q_RBR_BAD_REQUEST;
}

static bool serve(int fd) {
    uint8_t in[MHI2Q_RBR_REQUEST_SIZE], out[MHI2Q_RBR_RESPONSE_SIZE + 6 + REPLY_MAX];
    size_t length = MHI2Q_RBR_RESPONSE_SIZE;
    uint8_t status = MHI2Q_RBR_BAD_REQUEST;
    char id[MHI2Q_RBR_ID_MAX + 1] = {0};
    rbr_request request;
    if (!transfer(fd, in, sizeof(in), false)) return false;
    if (rbr_decode_request(in, &request) || request.airplay_port != AIRPLAY_PORT) {
        /* answered below */
    } else if (request.operation == MHI2Q_RBR_STATUS && !request.generation) {
        /* The HMI (TtWireless.java): 1 a phone wants CarPlay, 2 it has the receiver. Not held
         * up by a START. */
        status = MHI2Q_RBR_OK;
        memset(out + length, 0, 4);
        out[length] = g_active ? 2 : now() < g_wanted_until;
        length += 4;
    } else if (request.operation == MHI2Q_RBR_WIRED_DRAIN) {
        /* The HMI again: the user disconnected the phone. The HMI's stopService alone leaves the
         * session running, so end as after any session; wireless-start.sh starts the next one. */
        status = MHI2Q_RBR_OK;
        if (g_active) {
            LOG_INFO(LOG_MODULE, "the HMI ends the session");
            kill(getpid(), SIGTERM);
        }
    } else if (request.operation == MHI2Q_RBR_IAP2 || request.operation == MHI2Q_RBR_IAP2_POLL ||
               request.operation == MHI2Q_RBR_NOW_PLAYING) {
        size_t n = 0;
        status = phone_messages(fd, request.operation, out + length, &n);
        length += n;
    } else {
        pthread_mutex_lock(&g_state_lock);
        bool current = g_active && g_generation == request.generation;
        switch (request.operation) {
            case MHI2Q_RBR_START:
                status = start(request.generation);
                break;
            case MHI2Q_RBR_STOP:
                if (current) status = stop();
                break;
            case MHI2Q_RBR_QUIESCE:
                status = stop();
                break;
            case MHI2Q_RBR_IDENTITY:
                status = current ? identity(id) : MHI2Q_RBR_NOT_READY;
                if (status == MHI2Q_RBR_OK) {
                    size_t n = strlen(id);
                    out[length++] = (uint8_t)n;
                    out[length++] = 0;
                    memcpy(out + length, id, n);
                    length += n;
                }
                break;
            case MHI2Q_RBR_STATUS:
            case MHI2Q_RBR_HEALTH: {
                int state = current ? carplay_wireless_receiver_control(
                    server(), request.operation == MHI2Q_RBR_STATUS ? 4 : 5) : -1;
                /* A session this copy does not have ended with the one before it. */
                status = state >= 0 ? MHI2Q_RBR_OK
                         : current  ? MHI2Q_RBR_NOT_READY : MHI2Q_RBR_BAD_REQUEST;
                if (state >= 0) {
                    connect_phone_link(); /* again, should the HMI's software have let go */
                    out[length++] = (uint8_t)state;
                    out[length++] = 0;
                    out[length++] = 0;
                    out[length++] = 0;
                }
                break;
            }
            default:
                break;
        }
        pthread_mutex_unlock(&g_state_lock);
    }
    rbr_encode_response(out, status);
    return transfer(fd, out, length, true) && status == MHI2Q_RBR_OK;
}

static volatile int g_clients;

static void* client(void* argument) {
    int fd = (int)(intptr_t)argument;
    while (serve(fd)) {
    }
    close(fd);
    __sync_fetch_and_sub(&g_clients, 1);
    return NULL;
}

static void* control_loop(void* unused) {
    int fd, one = 1;
    struct sockaddr_in at = {0};
    struct timeval limit = {7, 0};
    sigset_t pipe_signal;
    (void)unused;
    sigemptyset(&pipe_signal);
    sigaddset(&pipe_signal, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_signal, NULL); /* the clients inherit it */
    fd = socket(AF_INET, SOCK_STREAM, 0);
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    at.sin_port = htons(CONTROL_PORT);
    if (fd < 0) return NULL;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(fd, (struct sockaddr*)&at, sizeof(at)) || listen(fd, CLIENTS)) {
        LOG_ERROR(LOG_MODULE, "control port: errno %d", errno);
        close(fd);
        return NULL;
    }
    LOG_INFO(LOG_MODULE, "waiting for the wireless daemon");
    for (;;) {
        pthread_t thread;
        int next = accept(fd, NULL, NULL);
        if (next < 0) {
            usleep(100000);
            continue;
        }
        fcntl(next, F_SETFD, FD_CLOEXEC);
        setsockopt(next, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
        setsockopt(next, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        if (__sync_add_and_fetch(&g_clients, 1) > CLIENTS ||
            pthread_create(&thread, NULL, client, (void*)(intptr_t)next)) {
            __sync_fetch_and_sub(&g_clients, 1);
            close(next);
        } else {
            pthread_detach(thread);
        }
    }
}

/* ---------------- functions dio_manager imports ---------------- */

/* The controller allocates the manager, runs its constructor and then allocates its
 * next object, so at that second return the manager is complete. */
HOOK_EXPORT void* _ZnwjRKSt9nothrow_t(unsigned size, const void* tag) {
    static void* (*real)(unsigned, const void*);
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    if (!real) real = dlsym(RTLD_NEXT, "_ZnwjRKSt9nothrow_t");
    void* result = real ? real(size, tag) : NULL;
    if (caller == RX_MANAGER_NEW && size == RX_MANAGER_BYTES && receiver_enabled()) {
        g_new_manager = result;
    } else if (caller == RX_NEXT_NEW && g_new_manager && !g_manager && receiver_enabled()) {
        pthread_t thread;
        if (*(const uint32_t*)g_new_manager != RX_MANAGER_VTABLE) {
            LOG_ERROR(LOG_MODULE, "unexpected manager object");
        } else {
            g_manager = g_new_manager;
            if (!pthread_create(&thread, NULL, control_loop, NULL)) pthread_detach(thread);
        }
    }
    return result;
}

/* The receiver announces itself on one named interface, stock the cable's. */
HOOK_EXPORT int CFObjectSetPropertyCString(void* object, void* queue, void* setter, uint32_t flags,
                                           void* property, void* qualifier, const void* value,
                                           size_t length) {
    static int (*real)(void*, void*, void*, uint32_t, void*, void*, const void*, size_t);
    if (!real) real = dlsym(RTLD_NEXT, "CFObjectSetPropertyCString");
    if (!real) return -1;
    if ((uintptr_t)__builtin_return_address(0) == RX_SET_INTERFACE && receiver_enabled()) {
        value = WIFI_INTERFACE;
        length = SIZE_MAX;
    }
    return real(object, queue, setter, flags, property, qualifier, value, length);
}

HOOK_EXPORT int AirPlayReceiverServerCreate(void** out) {
    static int (*real)(void**);
    void* (*retain)(void*) = dlsym(RTLD_DEFAULT, "CFRetain");
    if (!real) real = dlsym(RTLD_NEXT, "AirPlayReceiverServerCreate");
    int result = real ? real(out) : -1;
    if (!result && out && *out && retain && receiver_enabled()) {
        pthread_mutex_lock(&g_seen_lock);
        if (!g_server) g_server = retain(*out);
        pthread_mutex_unlock(&g_seen_lock);
    }
    return result;
}

HOOK_EXPORT int DNSServiceRegister(void** ref, uint32_t flags, uint32_t interface, const char* name,
                                   const char* type, const char* domain, const char* host,
                                   uint16_t port, uint16_t txt_length, const void* txt,
                                   void* callback, void* context) {
    static int (*real)(void**, uint32_t, uint32_t, const char*, const char*, const char*,
                       const char*, uint16_t, uint16_t, const void*, void*, void*);
    char id[MHI2Q_RBR_ID_MAX + 1];
    if (!real) real = dlsym(RTLD_NEXT, "DNSServiceRegister");
    int result = real ? real(ref, flags, interface, name, type, domain, host, port, txt_length,
                             txt, callback, context) : -1;
    if (receiver_enabled() && type && !strncmp(type, "_airplay._tcp", 13)) {
        LOG_INFO(LOG_MODULE, "announce on interface %u port %u: %d", interface, ntohs(port), result);
        if (!result && !rbr_copy_pairing_id(txt, txt_length, id)) {
            pthread_mutex_lock(&g_seen_lock);
            strcpy(g_identity, id);
            ++g_registrations;
            pthread_mutex_unlock(&g_seen_lock);
        }
    }
    return result;
}

/* The receiver ends a session when its interface reports no link. The hotspot can report
 * "no network" with a phone on it, so there up and running counts as a link. */
HOOK_EXPORT int SocketGetInterfaceInfo(int fd, const char* name, char* out_name, uint32_t* index,
                                       uint8_t* mac, uint32_t* media, uint32_t* flags,
                                       uint64_t* extended, uint64_t* other, uint32_t* transport) {
    static int (*real)(int, const char*, char*, uint32_t*, uint8_t*, uint32_t*, uint32_t*,
                       uint64_t*, uint64_t*, uint32_t*);
    uint32_t state = 0;
    if (!real) real = dlsym(RTLD_NEXT, "SocketGetInterfaceInfo");
    if (!real) return -1;
    int result = real(fd, name, out_name, index, mac, media, flags ? flags : &state, extended,
                      other, transport);
    if (flags) state = *flags;
    if (!result && other && name && !strcmp(name, WIFI_INTERFACE) && receiver_enabled() &&
        (state & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING))
        *other &= ~(uint64_t)NET_INTERFACE_INACTIVE;
    return result;
}

HOOK_EXPORT int bind(int fd, const struct sockaddr* address, socklen_t length) {
    static int (*real)(int, const struct sockaddr*, socklen_t);
    if (!real) real = dlsym(RTLD_NEXT, "bind");
    if (!real) {
        errno = ENOSYS;
        return -1;
    }
    if (prepare_airplay_listener(fd, address, length, g_enabled)) return -1;
    return real(fd, address, length);
}
