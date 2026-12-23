/*
 * MHI2 (Tegra 3) platform implementation -- OpenKODE window + EGL + GLES2
 *
 * The TT's displaymanager is an NVIDIA OpenKODE GUI manager: it composes every
 * client window and takes the displayable id from the window caption. The stock
 * libdisplayinit.so does the same as this file: kdInitializeNV, kdCreateWindow,
 * caption = id ("98"), size, kdRealizeWindow, then an EGL window surface. Placement,
 * crop and opacity come from Java through the displaymanager (TtKdkTile).
 *
 * Shaders compile at runtime (libGLESv2 loads NVIDIA's libcgdrv.so); there is no
 * GL_OES_get_program_binary, so gl_program_cache.h always compiles.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT window layer.
 */

#if defined(PLATFORM_QNX) && defined(PLATFORM_KD)

#include "log_stamp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <KD/kd.h>

#include "platform.h"
#include "protocol.h"

/* NVIDIA OpenKODE extensions in the unit's libKD.so (not in the SDP headers). */
KD_API KDint KD_APIENTRY kdInitializeNV(void);
KD_API KDint KD_APIENTRY kdTerminateNV(void);

/* The TT has a single display: the Virtual Cockpit, display 0. */
#define KD_DISPLAY_ID 0

/* touch_cursor.c builds this file with its own displayable. */
#ifndef KD_DISPLAYABLE_ID
#define KD_DISPLAYABLE_ID CR_DISPLAYABLE_ID
#endif

static EGLDisplay g_egl_display = EGL_NO_DISPLAY;
static EGLSurface g_egl_surface = EGL_NO_SURFACE;
static EGLContext g_egl_context = EGL_NO_CONTEXT;
static EGLConfig  g_egl_config  = 0;
static KDWindow  *g_window = NULL;
static int g_kd_ready = 0;
static int g_width = 0, g_height = 0;
static int g_window_expected = 0;
static volatile int g_should_close = 0;
static struct timespec g_recreate_last;

static int read_env_int(const char *name, int def) {
    const char *v = getenv(name);
    return (v && v[0]) ? atoi(v) : def;
}

static void destroy_window(void) {
    if (g_egl_display != EGL_NO_DISPLAY && g_egl_surface != EGL_NO_SURFACE) {
        eglMakeCurrent(g_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(g_egl_display, g_egl_surface);
        g_egl_surface = EGL_NO_SURFACE;
    }
    if (g_window) {
        if (kdDestroyWindow(g_window) != 0)
            fprintf(stderr, "platform_kd: kdDestroyWindow failed kd=%d\n", kdGetError());
        g_window = NULL;
    }
}

/* KD window captioned with our displayable id, plus an EGL surface on it. */
static int create_window_and_egl_surface(void) {
    char caption[16];
    KDint32 size[2];
    EGLNativeWindowType native = 0;

    g_window = kdCreateWindow(g_egl_display, g_egl_config, NULL);
    if (!g_window) {
        fprintf(stderr, "platform_kd: kdCreateWindow failed kd=%d\n", kdGetError());
        return -1;
    }
    snprintf(caption, sizeof(caption), "%d", KD_DISPLAYABLE_ID);
    if (kdSetWindowPropertycv(g_window, KD_WINDOWPROPERTY_CAPTION, caption) != 0) {
        fprintf(stderr, "platform_kd: caption \"%s\" failed kd=%d\n", caption, kdGetError());
        destroy_window();
        return -1;
    }
    size[0] = g_width;
    size[1] = g_height;
    if (kdSetWindowPropertyiv(g_window, KD_WINDOWPROPERTY_SIZE, size) != 0) {
        fprintf(stderr, "platform_kd: size %dx%d failed kd=%d\n", g_width, g_height, kdGetError());
        destroy_window();
        return -1;
    }
    if (kdRealizeWindow(g_window, &native) != 0) {
        fprintf(stderr, "platform_kd: kdRealizeWindow failed kd=%d\n", kdGetError());
        destroy_window();
        return -1;
    }
    g_egl_surface = eglCreateWindowSurface(g_egl_display, g_egl_config, native, NULL);
    if (g_egl_surface == EGL_NO_SURFACE) {
        fprintf(stderr, "platform_kd: eglCreateWindowSurface failed err=0x%x\n", eglGetError());
        destroy_window();
        return -1;
    }
    if (!eglMakeCurrent(g_egl_display, g_egl_surface, g_egl_surface, g_egl_context)) {
        fprintf(stderr, "platform_kd: eglMakeCurrent failed err=0x%x\n", eglGetError());
        destroy_window();
        return -1;
    }
    /* Same pacing as the MHI2Q renderer: 30 fps on a 60 Hz display. */
    if (!eglSwapInterval(g_egl_display, 2))
        fprintf(stderr, "platform_kd: eglSwapInterval(2) failed err=0x%x\n", eglGetError());
    fprintf(stderr, "%s platform_kd: window \"%s\" %dx%d realized\n", log_stamp(), caption,
            g_width, g_height);
    return 0;
}

/* Rebuild the window after the displaymanager dropped it; at most every 100 ms. */
static void platform_recreate_window(const char *reason) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long ms = (now.tv_sec - g_recreate_last.tv_sec) * 1000L +
              (now.tv_nsec - g_recreate_last.tv_nsec) / 1000000L;
    if (g_recreate_last.tv_sec && ms < 100) return;
    g_recreate_last = now;
    fprintf(stderr, "platform_kd: recreating window (reason=%s)\n", reason ? reason : "?");
    destroy_window();
    if (create_window_and_egl_surface() == 0)
        fprintf(stderr, "platform_kd: window recreated OK\n");
}

void platform_check_and_recover_window(void) {
    if (g_window_expected && g_egl_surface == EGL_NO_SURFACE)
        platform_recreate_window("egl surface missing");
}

void platform_release_displayable(void) {
    if (g_window) {
        destroy_window();
        fprintf(stderr, "platform_kd: window destroyed - displayable %d released\n",
                KD_DISPLAYABLE_ID);
    }
}

void platform_ensure_focus(void) {
}

static void signal_handler(int sig) {
    static const char msg_segv[] = "platform_kd: caught SIGSEGV\n";
    static const char msg_abrt[] = "platform_kd: caught SIGABRT\n";
    static const char msg_term[] = "platform_kd: caught SIGTERM\n";
    static const char msg_unk[]  = "platform_kd: caught signal\n";

    if (sig == SIGSEGV)      write(STDERR_FILENO, msg_segv, sizeof(msg_segv) - 1);
    else if (sig == SIGABRT) write(STDERR_FILENO, msg_abrt, sizeof(msg_abrt) - 1);
    else if (sig == SIGTERM) write(STDERR_FILENO, msg_term, sizeof(msg_term) - 1);
    else                     write(STDERR_FILENO, msg_unk,  sizeof(msg_unk)  - 1);

    g_should_close = 1;
    if (sig == SIGTERM) return;
    signal(sig, SIG_DFL);
    raise(sig);
}

int platform_init(int width, int height) {
    g_width = read_env_int("CR_WIDTH", width);
    g_height = read_env_int("CR_HEIGHT", height);

    signal(SIGTERM, signal_handler);
    signal(SIGSEGV, signal_handler);
    signal(SIGABRT, signal_handler);
    atexit(platform_release_displayable);
    setvbuf(stderr, NULL, _IOLBF, 0);

    fprintf(stderr, "platform_kd: displayable=%d display=%d pid=%d ppid=%d\n",
            KD_DISPLAYABLE_ID, KD_DISPLAY_ID, getpid(), getppid());
    fprintf(stderr, "platform_kd: LD_LIBRARY_PATH=%s\n",
            getenv("LD_LIBRARY_PATH") ? getenv("LD_LIBRARY_PATH") : "(unset)");

    if (kdInitializeNV() != 0) {
        fprintf(stderr, "platform_kd: FAIL kdInitializeNV kd=%d\n", kdGetError());
        return -1;
    }
    g_kd_ready = 1;

    g_egl_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_egl_display == EGL_NO_DISPLAY) {
        fprintf(stderr, "platform_kd: FAIL eglGetDisplay\n");
        return -1;
    }
    EGLint major, minor;
    if (!eglInitialize(g_egl_display, &major, &minor)) {
        fprintf(stderr, "platform_kd: FAIL eglInitialize err=0x%x\n", eglGetError());
        return -1;
    }
    fprintf(stderr, "%s platform_kd: EGL %d.%d\n", log_stamp(), major, minor);

    /* No MSAA; FXAA smooths edges. Alpha: the displaymanager blends us over the tile. */
    EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLint num_configs = 0;
    if (!eglChooseConfig(g_egl_display, config_attrs, &g_egl_config, 1, &num_configs) ||
        num_configs == 0) {
        fprintf(stderr, "platform_kd: FAIL eglChooseConfig err=0x%x\n", eglGetError());
        return -1;
    }

    EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    eglBindAPI(EGL_OPENGL_ES_API);
    g_egl_context = eglCreateContext(g_egl_display, g_egl_config, EGL_NO_CONTEXT, ctx_attrs);
    if (g_egl_context == EGL_NO_CONTEXT) {
        fprintf(stderr, "platform_kd: FAIL eglCreateContext err=0x%x\n", eglGetError());
        return -1;
    }

    if (create_window_and_egl_surface() != 0) return -1;
    g_window_expected = 1;

    fprintf(stderr, "platform_kd: EGL vendor=%s version=%s extensions=%s\n",
            eglQueryString(g_egl_display, EGL_VENDOR),
            eglQueryString(g_egl_display, EGL_VERSION),
            eglQueryString(g_egl_display, EGL_EXTENSIONS));
    fprintf(stderr, "platform_kd: GL vendor=%s renderer=%s version=%s extensions=%s\n",
            (const char *)glGetString(GL_VENDOR),
            (const char *)glGetString(GL_RENDERER),
            (const char *)glGetString(GL_VERSION),
            (const char *)glGetString(GL_EXTENSIONS));
    fprintf(stderr, "platform_kd: OK %dx%d\n", g_width, g_height);
    return 0;
}

int platform_swap(void) {
    static unsigned failure_streak = 0;
    if (g_egl_surface != EGL_NO_SURFACE &&
        eglSwapBuffers(g_egl_display, g_egl_surface) == EGL_TRUE) {
        if (failure_streak > 0)
            fprintf(stderr, "platform_kd: eglSwapBuffers recovered after %u failures\n",
                    failure_streak);
        failure_streak = 0;
        return 1;
    }
    EGLint err = eglGetError();
    failure_streak++;
    if (failure_streak == 1 || (failure_streak % 30u) == 0)
        fprintf(stderr, "platform_kd: eglSwapBuffers failed err=0x%x streak=%u -> recreate\n",
                err, failure_streak);
    platform_recreate_window("swap-failed");
    return 0;
}

/* Drain window events without blocking, as libdisplayinit does. */
void platform_poll(void) {
    const KDEvent *ev;
    if (!g_kd_ready) return;
    while ((ev = kdWaitEvent(0)) != NULL)
        kdDefaultEvent(ev);
}

int platform_should_close(void) {
    return g_should_close;
}

void platform_shutdown(void) {
    if (g_egl_display != EGL_NO_DISPLAY) {
        if (g_egl_context != EGL_NO_CONTEXT && g_egl_surface != EGL_NO_SURFACE) glFinish();
        platform_release_displayable();
        if (g_egl_context != EGL_NO_CONTEXT) {
            eglDestroyContext(g_egl_display, g_egl_context);
            g_egl_context = EGL_NO_CONTEXT;
        }
        eglTerminate(g_egl_display);
        g_egl_display = EGL_NO_DISPLAY;
    }
    if (g_kd_ready) {
        kdTerminateNV();
        g_kd_ready = 0;
    }
}

void platform_get_framebuffer_size(int *width, int *height) {
    *width = g_width;
    *height = g_height;
}

void platform_get_routing_ids(int *display_id, int *context_id, int *displayable_id) {
    if (display_id) *display_id = KD_DISPLAY_ID;
    if (context_id) *context_id = -1;   /* TT contexts are the stock G24 ones */
    if (displayable_id) *displayable_id = KD_DISPLAYABLE_ID;
}

int platform_key_tap(int key) {
    (void)key;
    return 0;
}

#endif /* PLATFORM_QNX && PLATFORM_KD */
