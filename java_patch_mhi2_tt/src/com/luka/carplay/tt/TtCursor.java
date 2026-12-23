/*
 * TtCursor - the touchpad cursor's window on the TT.
 *
 * The program touch_cursor owns window 97 with two pictures of the ring, at rest and pressed.
 * CursorPad says where the ring is; this class crops the right picture and moves and fades it
 * through the display manager. While the switch is off or the window is missing, the touchpad
 * stays a D-pad.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import de.audi.atip.hmi.view.IDisplayManager;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;

public final class TtCursor {
    /** The window's displayable (KD_DISPLAYABLE_ID of touch_cursor). */
    public static final int DISPLAYABLE = 97;
    public static final String PROGRAM = "/mnt/app/root/hooks/touch_cursor";
    /** One picture; the ring is in its middle. */
    private static final int SIZE = 128;
    private static final int MAIN = 0;
    private static final long CHECK_MS = 1000L;

    private static String readyFile = "/tmp/carplay_touch_cursor.ready";
    private static String proc = "/proc";
    private static long checkedAt;
    private static boolean windowUp;

    private final IDisplayManager dm;
    private boolean placed;
    private int lastX, lastY, lastOpacity;
    private boolean lastPressed;

    public TtCursor(IDisplayManager dm) {
        this.dm = dm;
        this.lastOpacity = -1;
        hide(); // a new window starts opaque in the top left corner
    }

    /** True while the touchpad drives the cursor instead of the D-pad. */
    public static boolean selected() {
        return TtSettings.isOn(TtSettings.CURSOR) && available();
    }

    /** True while touch_cursor runs and its window is up; looked up once a second. */
    public static synchronized boolean available() {
        long now = System.currentTimeMillis();
        if (now < checkedAt || now - checkedAt >= CHECK_MS) {
            checkedAt = now;
            String pid = readPid();
            windowUp = pid != null && new File(proc, pid).exists();
        }
        return windowUp;
    }

    private static String readPid() {
        try {
            BufferedReader in = new BufferedReader(new FileReader(readyFile));
            try {
                String line = in.readLine();
                return line != null && line.length() > 0 ? line : null;
            } finally {
                in.close();
            }
        } catch (IOException e) {
            return null;
        }
    }

    /** Puts the ring's middle at x, y on the screen. False: there is no window to show. */
    public synchronized boolean show(int x, int y, boolean moving, boolean pressed, float opacity, long now) {
        if (!available()) return false;
        if (!placed || x != lastX || y != lastY || pressed != lastPressed) {
            dm.setCropping(DISPLAYABLE, MAIN, 0, pressed ? SIZE : 0, SIZE, SIZE,
                x - SIZE / 2, y - SIZE / 2, SIZE, SIZE);
            placed = true;
            lastX = x;
            lastY = y;
            lastPressed = pressed;
        }
        fade((int) (opacity * 100.0F + 0.5F));
        return true;
    }

    public boolean renew(long now) {
        return available();
    }

    public synchronized void hide() {
        fade(0);
    }

    private void fade(int percent) {
        int value = Math.max(0, Math.min(100, percent));
        if (value == lastOpacity) return;
        dm.setOpacity(DISPLAYABLE, MAIN, value);
        lastOpacity = value;
    }

    /** Tests only: other places for the ready file and /proc. */
    static synchronized void setPaths(String ready, String procDir) {
        readyFile = ready;
        proc = procDir;
        checkedAt = 0L;
    }
}
