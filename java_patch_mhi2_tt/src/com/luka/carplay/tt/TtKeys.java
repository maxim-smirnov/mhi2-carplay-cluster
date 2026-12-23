/*
 * TtKeys - console key shortcuts on the TT, one switch for all.
 *
 * NAV opens Maps, MEDIA Now Playing, TEL Phone. RADIO, MENU and BACK stay stock. MEDIA cannot
 * open the playing app: that URL is filled in by the MHI2Q hook.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import com.luka.carplay.input.ConsoleKeyCarPlay;

public final class TtKeys {
    private TtKeys() {
    }

    /** Read on every key press, so the switch works without a restart. */
    public static int action(int key) {
        return ConsoleKeyCarPlay.defaultAction(key, TtSettings.isOn(TtSettings.KEYS), true);
    }
}
