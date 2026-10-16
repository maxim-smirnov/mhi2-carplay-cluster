package com.luka.carplay.tt;

/**
 * Route guidance and the TT's stock maneuver tile (KDK, displayable 20 on terminal 0).
 *
 * AltScreenModule.setNavActive() reports CarPlay route guidance here. The display manager
 * (TtKdkTile) gets it first and readies the renderer window in the tile, then the KDK handler
 * makes the stock HMI show the tile. The tile's visible crop comes back through
 * reportTileArea(); ClusterLayerController.maneuverViewport() hands it to the renderer.
 */
public final class TtKdk {
    /** maneuver_render's window (CR_DISPLAYABLE_ID). */
    public static final int RENDERER_DISPLAYABLE = 98;

    public interface GuidanceListener {
        void onGuidanceChanged(boolean active);
    }

    public interface AreaListener {
        void onTileAreaChanged();
    }

    private static final Object LOCK = new Object();
    private static boolean guidance;
    private static boolean tileLayer;
    private static GuidanceListener tileListener;
    private static GuidanceListener guidanceListener;
    private static AreaListener areaListener;
    private static int[] area = {59, 27, 210, 153};

    private TtKdk() {
    }

    public static void setGuidanceActive(boolean active) {
        GuidanceListener first;
        GuidanceListener second;
        synchronized (LOCK) {
            if (guidance == active) return;
            guidance = active;
            first = tileListener;
            second = guidanceListener;
        }
        if (first != null) first.onGuidanceChanged(active);
        if (second != null) second.onGuidanceChanged(active);
    }

    public static boolean isGuidanceActive() {
        synchronized (LOCK) {
            return guidance;
        }
    }

    /** The display manager's tile layer; set once its contexts carry the renderer window. */
    public static void setTileListener(GuidanceListener listener) {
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
