/*
 * TtKdkTile - the CarPlay maneuver renderer in the TT's stock maneuver tile.
 *
 * On a G24 (kombiType 4) cluster the stock maneuver tile is KDK displayable 20 in contexts
 * 79..157. The renderer window (98) goes directly above it there. While CarPlay route guidance
 * owns the tile, 98 follows the crop, position and opacity the stock HMI gives 20, and 20 is
 * held transparent. The stock HMI keeps placing, animating and backing the tile.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package de.audi.tghu.fwhmi;

import com.luka.carplay.framework.Log;
import com.luka.carplay.tt.TtKdk;
import java.io.File;
import org.dsi.ifc.displaymanagement.DisplayContext;

final class TtKdkTile implements TtKdk.GuidanceListener {
    private static final String TAG = "TtKdkTile";
    private static final int KDK = 20;
    private static final int TILE = TtKdk.RENDERER_DISPLAYABLE;
    private static final int MAIN = 0;
    private static final String RENDERER = "/mnt/app/root/hooks/maneuver_render";
    private static final String OFF_MARKER = "/mnt/app/carplay_tt_nokdk";

    private final DisplayManagerMIB2High dm;
    private boolean owns;
    private boolean tileShown;
    private int kdkOpacity = 100;
    private int cropX = 59, cropY = 27, cropW = 210, cropH = 153;
    private int kdkX = 1050, kdkY = 202;

    private TtKdkTile(DisplayManagerMIB2High dm) {
        this.dm = dm;
    }

    /** Called with the G24 context table; returns the tile layer, or null when it stays off. */
    static TtKdkTile install(DisplayManagerMIB2High dm, DisplayContext[] dc, int firstKdkContext) {
        if (new File(OFF_MARKER).exists() || !new File(RENDERER).exists()) {
            Log.i(TAG, "off: " + (new File(OFF_MARKER).exists() ? OFF_MARKER : "no " + RENDERER));
            return null;
        }
        int n = 0;
        for (int i = firstKdkContext; i < dc.length; i++) {
            if (dc[i] == null) continue;
            int[] list = dc[i].getDisplayableList();
            if (list == null || list.length == 0 || list[0] != KDK || contains(list, TILE)) continue;
            int[] withTile = new int[list.length + 1];
            withTile[0] = TILE;
            System.arraycopy(list, 0, withTile, 1, list.length);
            dc[i] = new DisplayContext(dc[i].getId(), withTile);
            n++;
        }
        if (n == 0) return null;
        TtKdkTile tile = new TtKdkTile(dm);
        TtKdk.setTileListener(tile);
        Log.w(TAG, "renderer window " + TILE + " above the KDK in " + n + " contexts");
        return tile;
    }

    private static boolean contains(int[] list, int id) {
        for (int i = 0; i < list.length; i++) {
            if (list[i] == id) return true;
        }
        return false;
    }

    public synchronized void onGuidanceChanged(boolean active) {
        if (active == owns) return;
        owns = active;
        Log.i(TAG, "CarPlay owns the tile: " + active);
        if (active) {
            place();
            show(kdkOpacity);
            dm.stockSetOpacity(KDK, MAIN, 0);
        } else {
            dm.stockSetOpacity(TILE, MAIN, 0);
            dm.stockSetOpacity(KDK, MAIN, kdkOpacity);
        }
    }

    /** setOpacity on the KDK. Returns true when it was handled here. */
    synchronized boolean opacity(int displayable, int terminal, int value) {
        if (displayable != KDK || terminal != MAIN) return false;
        kdkOpacity = value;
        if (!owns) return false;
        show(value);
        dm.stockSetOpacity(KDK, MAIN, 0);
        return true;
    }

    /** After setPosition on any displayable. */
    synchronized void position(int displayable, int terminal, int x, int y) {
        if (displayable != KDK || terminal != MAIN) return;
        kdkX = x;
        kdkY = y;
        if (owns) place();
    }

    /** After setCropping on any displayable. */
    synchronized void cropping(int displayable, int terminal, int sx, int sy, int w, int h, int tx, int ty) {
        if (displayable != KDK || terminal != MAIN) return;
        cropX = sx;
        cropY = sy;
        cropW = w;
        cropH = h;
        kdkX = tx;
        kdkY = ty;
        if (owns) place();
    }

    private void show(int value) {
        if (!tileShown) {
            /* The stock opacity cache starts at 100; make sure the first value really goes out. */
            dm.stockSetOpacity(TILE, MAIN, 0);
            tileShown = true;
        }
        dm.stockSetOpacity(TILE, MAIN, value);
    }

    private void place() {
        dm.stockSetCropping(TILE, MAIN, cropX, cropY, cropW, cropH, kdkX, kdkY, cropW, cropH);
        TtKdk.reportTileArea(cropX, cropY, cropW, cropH);
    }
}
