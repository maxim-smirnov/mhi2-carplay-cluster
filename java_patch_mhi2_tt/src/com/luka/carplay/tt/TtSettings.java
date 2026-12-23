/*
 * TtSettings - the TT feature switches.
 *
 * One empty file per switch that is on, in the MMX's persistent storage. The settings page, the
 * mm-ipod wrapper and the tools card all use these files, so there is one state and it is there
 * before the HMI has started.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

public final class TtSettings {
    public static final String RGI = "carplay_tt_rgi";
    public static final String DEST = "carplay_tt_dest";
    public static final String VEHICLE = "carplay_tt_vehicle";
    public static final String DIESEL = "carplay_tt_diesel";
    public static final String KEYS = "carplay_tt_keys";
    public static final String CURSOR = "carplay_tt_cursor";
    public static final String COVER = "carplay_tt_cover";
    public static final String CALLS = "carplay_tt_calls";
    public static final String SIRI = "carplay_tt_siri";
    public static final String WIRELESS = "carplay_tt_wireless";

    private static final String DIR = "/mnt/persist/carplay_tt";
    private static String dir = DIR;

    private TtSettings() {
    }

    public static boolean isOn(String name) {
        return new File(dir, name).exists();
    }

    /** Switches and answers what the switch is now: the old state when the write failed. */
    public static boolean set(String name, boolean on) {
        File file = new File(dir, name);
        if (on && !file.exists()) {
            try {
                file.getParentFile().mkdirs();
                new FileOutputStream(file).close();
            } catch (IOException e) {
                return file.exists();
            }
        } else if (!on) {
            file.delete();
        }
        return file.exists();
    }

    /** Tests only: another directory, null for the real one. */
    public static void setDir(String path) {
        dir = path != null ? path : DIR;
    }
}
