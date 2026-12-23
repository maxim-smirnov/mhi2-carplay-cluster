/*
 * touch_cursor -- the touchpad cursor's window on the Audi TT (MHI2)
 *
 * An OpenKODE window (displayable 97, platform_kd.c) with two pictures, one above the
 * other: the ring at rest and the ring while pressed, both drawn by the MHI2Q cursor code
 * (hook/touch_cursor/cursor_overlay.c). Nothing here follows the finger: Java
 * (com.luka.carplay.tt.TtCursor) crops one of the two, moves it and fades it through the
 * displaymanager, so an idle cursor costs one swap every two seconds.
 *
 * READY_FILE holds our pid while the window is on the displaymanager. Java checks it before
 * it takes the touchpad.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../hook/touch_cursor/cursor_overlay.h"

#ifndef TOUCH_CURSOR_TESTING
#include <GLES2/gl2.h>
#include "log_stamp.h"
#include "platform.h"
#endif

#define READY_FILE   "/tmp/carplay_touch_cursor.ready"
#define FRAMES       2
#define WINDOW_W     CURSOR_CANVAS_W
#define WINDOW_H     (FRAMES * CURSOR_CANVAS_H)
#define FRAME_BYTES  (CURSOR_CANVAS_W * CURSOR_CANVAS_H * 4)
#define REPAINT_S    2      /* also notices a window the displaymanager dropped */

/* ---------------- pictures ---------------- */
/* Premultiplied RGBA, rest first and pressed below it. */
static void draw_pictures(uint8_t *pixels) {
    for (int i = 0; i < FRAMES; i++) {
        cursor_state_t st = { .flags = CURSOR_FLAG_VISIBLE | (i ? CURSOR_FLAG_PRESSED : 0), .alpha = 255 };
        cursor_overlay_render_rgba(pixels + i * FRAME_BYTES, CURSOR_CANVAS_W * 4,
                                   CURSOR_CANVAS_W, CURSOR_CANVAS_H, &st);
    }
}

#ifndef TOUCH_CURSOR_TESTING
static const char VERTEX[] =
    "attribute vec2 pos; varying vec2 uv;"
    "void main() { uv = vec2(pos.x, 1.0 - pos.y); gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0); }";
static const char FRAGMENT[] =
    "precision mediump float; varying vec2 uv; uniform sampler2D tex;"
    "void main() { gl_FragColor = texture2D(tex, uv); }";

/* ---------------- drawing ---------------- */
static GLuint compile(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    fprintf(stderr, "touch_cursor: shader 0x%x failed\n", (unsigned)type);
    return 0;
}

static int scene_init(void) {
    static const GLfloat quad[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    static uint8_t pixels[FRAMES * FRAME_BYTES];
    GLuint vs = compile(GL_VERTEX_SHADER, VERTEX), fs = compile(GL_FRAGMENT_SHADER, FRAGMENT);
    GLuint program = glCreateProgram(), texture = 0;
    GLint ok = 0;
    if (!vs || !fs) return -1;
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glBindAttribLocation(program, 0, "pos");
    glLinkProgram(program);
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) return -1;
    glUseProgram(program);

    draw_pictures(pixels);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, WINDOW_W, WINDOW_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glEnableVertexAttribArray(0);
    return glGetError() == GL_NO_ERROR ? 0 : -1;
}

static int paint(void) {
    glViewport(0, 0, WINDOW_W, WINDOW_H);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    return platform_swap();
}

/* ---------------- ready file ---------------- */
static void set_ready(int ready) {
    static int now = -1;
    FILE *f;
    if (ready == now) return;
    now = ready;
    if (!ready) {
        unlink(READY_FILE);
        return;
    }
    f = fopen(READY_FILE, "w");
    if (f) {
        fprintf(f, "%d\n", (int)getpid());
        fclose(f);
    }
    fprintf(stderr, "%s touch_cursor: ready%s\n", log_stamp(), f ? "" : " (no " READY_FILE ")");
}

/* ---------------- main ---------------- */
int main(void) {
    set_ready(0);
    if (platform_init(WINDOW_W, WINDOW_H) != 0 || scene_init() != 0) {
        fprintf(stderr, "touch_cursor: FAIL init\n");
        platform_shutdown();
        return 1;
    }
    while (!platform_should_close()) {
        platform_poll();
        platform_check_and_recover_window();
        set_ready(paint());
        sleep(REPAINT_S);
    }
    set_ready(0);
    platform_shutdown();
    return 0;
}
#endif /* TOUCH_CURSOR_TESTING */
