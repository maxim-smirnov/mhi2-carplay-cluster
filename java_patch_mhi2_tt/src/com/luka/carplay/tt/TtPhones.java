/*
 * TtPhones - what the HMI and the wireless daemon tell each other about the phones on the hotspot.
 *
 * All of it is in small files that the daemon has already (wireless/daemon, recovery.rs and
 * hmi_link.rs). A phone's key is its Bluetooth address, "bt:XX:XX:XX:XX:XX:XX".
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import com.luka.carplay.framework.Log;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;

final class TtPhones {
    private static final String TAG = "TtWireless";
    private static final int KNOWN_MAX = 8;
    /** The daemon's runtime files and the ones that stay. */
    static String runtime = "/tmp", stored = "/mnt/persist/carplay_tt";

    /** Phones that had CarPlay over Wi-Fi, the last one first: the daemon looks for these. */
    private final List known = new ArrayList();
    /** Of these, the ones the user turned down for good. */
    private final List denied = new ArrayList();
    private int picked = (int) (System.currentTimeMillis() / 1000) & 0x3fffffff;

    TtPhones() {
        List lines = lines(policy());
        for (Iterator i = lines.iterator(); i.hasNext(); ) {
            String line = (String) i.next();
            if (line.startsWith("known=")) add(this.known, line.substring(6));
            else if (line.startsWith("denied=")) add(this.denied, line.substring(7));
        }
    }

    private static void add(List to, String key) {
        if (isKey(key) && !to.contains(key)) to.add(key);
    }

    static boolean isKey(String s) {
        if (s == null || s.length() != 20 || !s.startsWith("bt:")) return false;
        for (int i = 3; i < 20; ++i) {
            char c = s.charAt(i);
            if (i % 3 == 2 ? c != ':' : (c < '0' || c > '9') && (c < 'A' || c > 'F')) return false;
        }
        return true;
    }

    // ---- From the daemon -------------------------------------------------------------------

    /** The phone the receiver is asked for, null when the daemon did not say. */
    String wanted() {
        List lines = lines(new File(runtime, "carplay_wireless_peer"));
        String key = lines.isEmpty() ? null : (String) lines.get(0);
        return isKey(key) ? key : null;
    }

    /** Is this phone's CarPlay channel open over Bluetooth? The file has the address backwards. */
    boolean isNear(String key) {
        List lines = lines(new File(runtime, "carplay_rfcomm_active"));
        if (lines.isEmpty() || !isKey(key)) return false;
        StringBuffer address = new StringBuffer();
        for (int i = 18; i >= 3; i -= 3) {
            address.append(key.substring(i, i + 2));
            if (i > 3) address.append(':');
        }
        return address.toString().equals(lines.get(0));
    }

    /** The name the phone gave itself. */
    String name(String key) {
        for (Iterator i = lines(new File(stored, "wireless_peer_names.conf")).iterator(); i.hasNext(); ) {
            String line = (String) i.next();
            if (line.length() > 21 && line.startsWith(key) && line.charAt(20) == '\t') return line.substring(21);
        }
        return "iPhone";
    }

    // ---- To the daemon ---------------------------------------------------------------------

    /** The user picked this phone, look for it now. */
    void pick(String key) {
        write(new File(runtime, "carplay_manual_peer"), ++this.picked + " " + key + "\n");
    }

    void used(String key) {
        if (!isKey(key)) return;
        if (!this.known.isEmpty() && key.equals(this.known.get(0)) && !this.denied.contains(key)) return;
        this.known.remove(key);
        this.known.add(0, key);
        while (this.known.size() > KNOWN_MAX) this.known.remove(KNOWN_MAX);
        this.denied.remove(key);
        this.save();
    }

    void refused(String key) {
        if (!isKey(key) || this.denied.contains(key)) return;
        this.denied.add(0, key);
        while (this.denied.size() > KNOWN_MAX) this.denied.remove(KNOWN_MAX);
        this.save();
    }

    void forget(String key) {
        if (this.known.remove(key) | this.denied.remove(key)) this.save();
    }

    String[] known() {
        return (String[]) this.known.toArray(new String[this.known.size()]);
    }

    private static File policy() {
        return new File(stored, "wireless_policy.conf");
    }

    private void save() {
        StringBuffer s = new StringBuffer("version=1\nwireless=1\nauto=1\n");
        if (!this.known.isEmpty()) s.append("last_used=").append(this.known.get(0)).append('\n');
        for (Iterator i = this.known.iterator(); i.hasNext(); ) s.append("known=").append(i.next()).append('\n');
        for (Iterator i = this.denied.iterator(); i.hasNext(); ) s.append("denied=").append(i.next()).append('\n');
        File file = policy(), next = new File(stored, "wireless_policy.new");
        if (write(next, s.toString()) && !next.renameTo(file)) Log.w(TAG, "known phones not saved");
    }

    // ---- Files -----------------------------------------------------------------------------

    private static List lines(File file) {
        List lines = new ArrayList();
        BufferedReader in = null;
        try {
            in = new BufferedReader(new InputStreamReader(new FileInputStream(file), "UTF-8"));
            for (String line; lines.size() < 40 && (line = in.readLine()) != null; ) lines.add(line.trim());
        } catch (IOException e) {
            // Not there: nothing to say.
        }
        try {
            if (in != null) in.close();
        } catch (IOException e) {
            // Read already.
        }
        return lines;
    }

    private static boolean write(File file, String text) {
        try {
            OutputStreamWriter out = new OutputStreamWriter(new FileOutputStream(file), "UTF-8");
            try {
                out.write(text);
            } finally {
                out.close();
            }
            return true;
        } catch (IOException e) {
            Log.w(TAG, file.getPath(), e);
            return false;
        }
    }
}
