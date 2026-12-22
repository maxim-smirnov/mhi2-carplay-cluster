package com.luka.carplay.tt;

import com.luka.carplay.input.ConsoleKeyCarPlay;
import java.io.File;

/**
 * Console key shortcuts on the TT. There is no CarPlay settings menu, so a marker file switches
 * them on: NAV opens Maps, MEDIA Now Playing, TEL Phone. RADIO, MENU and BACK stay stock.
 * MEDIA cannot open the playing app: that URL is filled in by the MHI2Q hook.
 */
public final class TtKeys {
    private static final String MARKER = "/mnt/app/carplay_tt_keys";
    private static String marker = MARKER;

    private TtKeys() {
    }

    /** Read on every key press, so the marker works without a restart. */
    public static int action(int key) {
        return ConsoleKeyCarPlay.defaultAction(key, new File(marker).exists(), true);
    }

    /** Tests only: another marker path, null for the real one. */
    public static void setMarker(String path) {
        marker = path != null ? path : MARKER;
    }
}
