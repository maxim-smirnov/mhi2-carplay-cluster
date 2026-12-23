/*
 * TtKdk - route guidance and the TT's stock maneuver tile (KDK, displayable 20 on terminal 0).
 *
 * AltScreenModule.setNavActive() reports CarPlay route guidance here. On start the display
 * manager (TtKdkTile) readies the renderer window in the tile, then the KDK handler makes the
 * stock HMI show the tile; on route end the handler hides it first. Route end is held a few
 * seconds so a waypoint does not blank the tile. The tile's visible crop comes back through
 * reportTileArea(); ClusterLayerController.maneuverViewport() hands it to the renderer.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

public final class TtKdk {
    /** maneuver_render's window (CR_DISPLAYABLE_ID). */
    public static final int RENDERER_DISPLAYABLE = 98;

    public interface GuidanceListener {
        void onGuidanceChanged(boolean active);
    }

    public interface AreaListener {
        void onTileAreaChanged();
    }

    /** A route that ends at a waypoint starts again within a few seconds; keep the tile meanwhile. */
    private static final long RELEASE_HOLD_MS = 4500;

    /* NOTIFY serializes state changes with their listener calls, so a late release can never
     * overtake a newer start. Order: NOTIFY, then the listeners' own locks, then LOCK. */
    private static final Object NOTIFY = new Object();
    private static final Object LOCK = new Object();
    private static boolean guidance;
    private static boolean releasing;
    private static int releaseSeq;
    private static long releaseHold = RELEASE_HOLD_MS;
    private static boolean tileLayer;
    private static GuidanceListener tileListener;
    private static GuidanceListener guidanceListener;
    private static AreaListener areaListener;
    private static int[] area = {59, 27, 210, 153};

    private TtKdk() {
    }

    /** Route end is held for RELEASE_HOLD_MS; a new route in that time keeps the tile up. */
    public static void setGuidanceActive(boolean active) {
        if (active) {
            apply(true, -1);
            return;
        }
        int seq;
        long hold;
        synchronized (LOCK) {
            if (!guidance || releasing) return;
            hold = releaseHold;
            if (hold <= 0) {
                seq = -1;
            } else {
                releasing = true;
                seq = ++releaseSeq;
            }
        }
        if (seq < 0) apply(false, -1);
        else scheduleRelease(seq, hold);
    }

    /** Tests only: the route-end hold in ms, 0 to release at once. */
    public static void setReleaseHold(long ms) {
        synchronized (LOCK) {
            releaseHold = ms;
        }
    }

    private static void scheduleRelease(final int seq, final long hold) {
        Thread t = new Thread(new Runnable() {
            public void run() {
                try {
                    Thread.sleep(hold);
                } catch (InterruptedException e) {
                }
                apply(false, seq);
            }
        }, "tt-kdk-release");
        t.setDaemon(true);
        t.start();
    }

    /* seq >= 0: the delayed release with that number, dropped if a start cancelled it.
     * Start: the tile readies the renderer, then the handler shows the tile.
     * End: the handler hides the tile, then the tile gives the stock KDK back. */
    private static void apply(boolean active, int seq) {
        synchronized (NOTIFY) {
            GuidanceListener tile;
            GuidanceListener handler;
            synchronized (LOCK) {
                if (seq >= 0) {
                    if (!releasing || releaseSeq != seq) return;
                    releasing = false;
                } else if (active && releasing) {
                    releasing = false;
                    releaseSeq++;
                }
                if (guidance == active) return;
                guidance = active;
                tile = tileListener;
                handler = guidanceListener;
            }
            if (active) {
                if (tile != null) tile.onGuidanceChanged(true);
                if (handler != null) handler.onGuidanceChanged(true);
            } else {
                if (handler != null) handler.onGuidanceChanged(false);
                if (tile != null) tile.onGuidanceChanged(false);
            }
        }
    }

    public static boolean isGuidanceActive() {
        synchronized (LOCK) {
            return guidance;
        }
    }

    /** The display manager's tile layer; set once its contexts carry the renderer window. */
    public static void setTileListener(GuidanceListener listener) {
        synchronized (NOTIFY) {
            boolean active;
            GuidanceListener second;
            synchronized (LOCK) {
                tileListener = listener;
                tileLayer = listener != null;
                active = guidance;
                second = guidanceListener;
            }
            if (listener != null) listener.onGuidanceChanged(active);
            if (second != null) second.onGuidanceChanged(active);
        }
    }

    public static void setGuidanceListener(GuidanceListener listener) {
        synchronized (LOCK) {
            guidanceListener = listener;
        }
    }

    public static void clearGuidanceListener(GuidanceListener listener) {
        synchronized (LOCK) {
            if (guidanceListener == listener) guidanceListener = null;
        }
    }

    public static void setAreaListener(AreaListener listener) {
        synchronized (LOCK) {
            areaListener = listener;
        }
    }

    /** Visible crop of the tile in the renderer's 328x181 frame, or null when there is no tile layer. */
    public static int[] tileAreaIfActive() {
        synchronized (LOCK) {
            return tileLayer ? new int[]{area[0], area[1], area[2], area[3]} : null;
        }
    }

    public static void reportTileArea(int x, int y, int w, int h) {
        AreaListener listener;
        synchronized (LOCK) {
            if (area[0] == x && area[1] == y && area[2] == w && area[3] == h) return;
            area = new int[]{x, y, w, h};
            listener = areaListener;
        }
        if (listener != null) listener.onTileAreaChanged();
    }
}
