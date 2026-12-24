package com.luka.carplay.tt;

import com.luka.carplay.core.EarlyMode;
import de.esolutions.fw.util.commons.job.*;
import java.io.DataInputStream;
import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.lang.reflect.Proxy;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;
import org.dsi.ifc.smartphoneintegration.*;

/* The wireless phone in the HMI's list: a stand-in receiver, Integrator and HMI listener. */
public final class TtWirelessTest {
    static final List<String> hmi = Collections.synchronizedList(new ArrayList<String>());
    static final List<String> integrator = Collections.synchronizedList(new ArrayList<String>());
    static volatile int state = -1;   // the receiver's answer, -1: not running
    static volatile boolean slow;

    static void expect(String what, String... lines) throws Exception {
        for (int i = 0; i < 300 && hmi.size() < lines.length; ++i) Thread.sleep(20);
        if (!hmi.equals(Arrays.asList(lines))) throw new AssertionError(what + ": " + hmi);
        hmi.clear();
    }

    static String describe(Object[] args) {
        StringBuilder s = new StringBuilder();
        for (Object a : args == null ? new Object[0] : args) {
            if (a instanceof Device[]) {
                for (Device d : (Device[]) a) s.append(" [").append(d.deviceID).append(' ').append(d.deviceName).append(' ').append(d.deviceAddress).append(' ').append(d.connectionType).append(' ').append(d.connectionMethod).append(']');
            } else s.append(' ').append(a);
        }
        return s.toString();
    }

    static <T> T record(Class<T> c, List<String> to) {
        return c.cast(Proxy.newProxyInstance(c.getClassLoader(), new Class[]{c}, (p, m, a) -> {
            to.add(m.getName() + describe(a));
            return null;
        }));
    }

    static void receiver(ServerSocket server) {
        try {
            for (;;) {
                Socket s = server.accept();
                try {
                    DataInputStream in = new DataInputStream(s.getInputStream());
                    OutputStream out = s.getOutputStream();
                    byte[] q = new byte[16];
                    while (state >= 0) {
                        in.readFully(q);
                        if (q[0] != 'C' || q[5] != 6 && q[5] != 4 || (q[12] & 255 | q[13] << 8) != 5000) throw new AssertionError("request");
                        while (slow) Thread.sleep(20);
                        if (q[5] == 4) {
                            // The session's end is the receiver's as well.
                            ++ended;
                            state = 0;
                            out.write(new byte[]{'C', 'P', 'R', 'A', 2, 0, 0, 0});
                            break;
                        }
                        // 9: not started yet, the receiver answers without a state and hangs up.
                        out.write(state == 9 ? new byte[]{'C', 'P', 'R', 'A', 2, 1, 0, 0}
                            : new byte[]{'C', 'P', 'R', 'A', 2, 0, 0, 0, (byte) state, 0, 0, 0});
                        if (state == 9) break;
                    }
                } catch (java.io.IOException e) {
                    // the watcher closed it
                }
                s.close();
            }
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
    }

    // The phone in the daemon's files, its address backwards, and a second one.
    static final String A = "bt:A4:83:E7:11:22:33", A_NEAR = "33:22:11:E7:83:A4", B = "bt:A4:83:E7:44:55:66";
    static File dir;
    static volatile int ended;
    static volatile String active;   // the HMI's active phone
    static final Set<String> inHmi = Collections.synchronizedSet(new HashSet<String>());
    static volatile boolean refused, running;

    static void write(String name, String text) throws IOException {
        Files.write(new File(dir, name).toPath(), text.getBytes(StandardCharsets.UTF_8));
    }

    static String read(String name) throws IOException {
        return new String(Files.readAllBytes(new File(dir, name).toPath()), StandardCharsets.UTF_8);
    }

    static void waitFor(String what, java.util.concurrent.Callable<Boolean> c) throws Exception {
        for (int i = 0; i < 200 && !c.call(); ++i) Thread.sleep(20);
        if (!c.call()) throw new AssertionError(what);
    }

    /** Nothing more is said for a while. */
    static void quiet(String what) throws Exception {
        Thread.sleep(1300);
        expect(what);
    }

    public static void main(String[] args) throws Exception {
        dir = Files.createTempDirectory("wireless").toFile();
        TtSettings.setDir(dir.getPath());
        TtPhones.runtime = TtPhones.stored = dir.getPath();
        TtWireless.stayMs = 1500;
        TtWireless.pickMs = 2500;
        TtWireless.switchMs = 2500;
        TtWireless.settleMs = 600;
        TtWireless.stock = new TtWireless.Hmi() {
            String activeAddress() { return active; }
            boolean lists(String address) { return inHmi.contains(address); }
            boolean isRefused(String address) { return refused; }
            boolean isServiceRunning() { return running; }
        };
        final ServerSocket server = new ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"));
        TtWireless.port = server.getLocalPort();
        Thread t = new Thread(() -> receiver(server));
        t.setDaemon(true);
        t.start();

        // The patched stock controller sends both through TtWireless.
        Class<?> c = Class.forName("de.audi.app.terminalmode.dsi.smartphoneintegration.SmartphoneIntegrationDSILifecycleController");
        if (c.getProtectionDomain().getCodeSource().getLocation().getPath().indexOf("carplay_hook_mhi2_tt") < 0)
            throw new AssertionError("stock controller");

        DSISmartphoneIntegrationListener link = TtWireless.listener(record(DSISmartphoneIntegrationListener.class, hmi));
        DSISmartphoneIntegration service = TtWireless.service(record(DSISmartphoneIntegration.class, integrator));
        Device usb = new Device(1, "Phone", 1, "usb", 4), stick = new Device(2, "Other", 1, "usb2", 8);
        final int a = TtWireless.ID, b = a + 1;
        String on = "updateDeviceConnectionState " + a + " 1 2 1", started = "updateDeviceConnectionState " + a + " 2 2 1",
            off = "updateDeviceConnectionState " + a + " 0 2 1", listA = "updateDiscoveredDevices [7100 iPhone " + A + " 2 6] 1",
            empty = "updateDiscoveredDevices 1", listUsb = "updateDiscoveredDevices [1 Phone usb 1 4] 1";

        state = 1;
        write("carplay_wireless_peer", A + "\n");
        quiet("switched off");
        TtSettings.set(TtSettings.WIRELESS, true);
        service.setNotification(DSISmartphoneIntegration.ATTR_SWAPSTATUS, link);
        quiet("the HMI still starts");
        service.setNotification(new int[]{1, 2, 4}, link);
        integrator.clear();
        expect("phone on the hotspot", listA);
        inHmi.add(A);
        // The phone's mode report waits for the service, the newest one counts.
        final List<String> modes = new ArrayList<String>();
        final DispatcherBase now = new DispatcherBase(null, null, null, null) {
            public Job execute(Object job) {
                ((Runnable) job).run();
                return null;
            }
        };
        if (!EarlyMode.hold(now, () -> modes.add("old")) || !EarlyMode.hold(now, () -> modes.add("new"))) throw new AssertionError("early");
        EarlyMode.serviceStarted();
        if (!modes.equals(Arrays.asList("new")) || EarlyMode.hold(now, () -> modes.add("later"))) throw new AssertionError("after the start: " + modes);
        EarlyMode.serviceStopped();
        EarlyMode.serviceStarted();
        if (!modes.equals(Arrays.asList("new", "later"))) throw new AssertionError("started again: " + modes);
        service.connectDevice(a, 2);
        expect("connect", on, started);
        waitFor("remembered", () -> new File(dir, "wireless_policy.conf").exists());
        if (!read("wireless_policy.conf").equals("version=1\nwireless=1\nauto=1\nlast_used=" + A + "\nknown=" + A + "\n"))
            throw new AssertionError(read("wireless_policy.conf"));

        // The phone tells its name once it is in.
        write("wireless_peer_names.conf", B + "\tOther\n" + A + "\tiPhone von J\u00f6rg\n");
        String named = "updateDiscoveredDevices [7100 iPhone von J\u00f6rg " + A + " 2 6] 1";
        expect("name", named);
        state = 2;
        // Another phone asks while this one has the receiver.
        write("carplay_wireless_peer", B + "\n");
        quiet("the second phone waits");
        write("carplay_wireless_peer", A + "\n");

        // Disconnected by the user: it stays in the list over the gap and while it is near.
        service.disconnectDevice(a);
        expect("disconnect", off);
        waitFor("the phone's session ends too", () -> ended == 1 && state == 0);
        quiet("stays for a while");
        state = 1;
        quiet("asks again, the HMI does not care");
        write("carplay_rfcomm_active", A_NEAR + "\n");
        state = 0;
        Thread.sleep(2000);
        quiet("near");
        // Picked in the list: the daemon looks for it.
        service.connectDevice(a, 2);
        waitFor("picked", () -> read("carplay_manual_peer").endsWith(" " + A + "\n"));
        int first = Integer.parseInt(read("carplay_manual_peer").split(" ")[0]);
        quiet("looking");
        state = 1;
        expect("found", on, started);
        service.disconnectDevice(a);
        expect("disconnect again", off);
        state = 0;
        quiet("near again");
        service.connectDevice(a, 2);
        waitFor("a new number", () -> Integer.parseInt(read("carplay_manual_peer").split(" ")[0]) == first + 1);
        expect("does not come", off);
        new File(dir, "carplay_rfcomm_active").delete();
        expect("out of reach", empty);

        // Turned down for good: the daemon does not look for it.
        state = 1;
        expect("back", named);
        refused = true;
        service.disconnectDevice(a);
        expect("no", off);
        waitFor("denied", () -> read("wireless_policy.conf").endsWith("denied=" + A + "\n"));
        TtPhones again = new TtPhones(); // after a restart
        if (!Arrays.asList(again.known()).equals(Arrays.asList(A))) throw new AssertionError("known: " + Arrays.asList(again.known()));
        again.forget(B);
        if (!read("wireless_policy.conf").endsWith("known=" + A + "\ndenied=" + A + "\n")) throw new AssertionError(read("wireless_policy.conf"));
        refused = false;
        service.connectDevice(a, 2);
        expect("yes after all", on, started);
        waitFor("not denied", () -> read("wireless_policy.conf").indexOf("denied") < 0);
        if (!integrator.isEmpty()) throw new AssertionError("Integrator asked: " + integrator);

        link.updateDiscoveredDevices(new Device[]{stick}, 1);
        expect("next to another phone", "updateDiscoveredDevices [2 Other usb2 1 8] [7100 iPhone von J\u00f6rg " + A + " 2 6] 1");
        // The cable takes over once the HMI has let go of the wireless phone.
        active = A;
        link.updateDiscoveredDevices(new Device[]{usb}, 1);
        expect("wireless out first", empty, off);
        Thread.sleep(500);
        expect("HMI still busy");
        running = true;
        active = null;
        Thread.sleep(500);
        expect("HMI stops the service last");
        running = false;
        Thread.sleep(300);
        expect("HMI still settles");
        expect("the cable", listUsb);
        service.connectDevice(1, 2);
        service.disconnectDevice(1);
        if (!integrator.equals(Arrays.asList("connectDevice 1 2", "disconnectDevice 1"))) throw new AssertionError(integrator.toString());
        EarlyMode.sessionEnded();
        Thread.sleep(1300);
        if (EarlyMode.hold(now, () -> { })) throw new AssertionError("the cable needs no waiting");
        link.updateDeviceConnectionState(1, 2, 2, 1);
        link.updateDiscoveredDevices(null, 0);
        expect("passed on", "updateDeviceConnectionState 1 2 2 1", "updateDiscoveredDevices null 0");
        active = "usb";
        link.updateDiscoveredDevices(new Device[0], 1);
        expect("cable out", empty);
        active = null;
        expect("wireless again", named);
        // An HMI that never lets go does not hide the phone for good.
        active = A;
        link.updateDiscoveredDevices(new Device[]{usb}, 1);
        expect("wireless out", empty);
        expect("the cable after a while", listUsb);
        active = null;
        link.updateDiscoveredDevices(new Device[0], 1);
        expect("and back", named);
        service.connectDevice(a, 2);
        expect("connected", on, started);

        slow = true;
        Thread.sleep(4500);
        slow = false;
        quiet("a late answer changes nothing");

        state = -1;
        expect("receiver ended", empty, off);
        state = 9;
        Thread.sleep(1300);
        state = 0;
        quiet("no phone");
        write("carplay_wireless_peer", B + "\n");
        state = 1;
        expect("the second phone", "updateDiscoveredDevices [" + b + " Other " + B + " 2 6] 1");
        // The user takes longer to answer than the daemon asks.
        write("carplay_rfcomm_active", "66:55:44:E7:83:A4\n");
        state = 0;
        quiet("the question is still open");
        service.connectDevice(b, 2);
        waitFor("answered", () -> read("carplay_manual_peer").endsWith(" " + B + "\n"));
        state = 1;
        expect("late yes", "updateDeviceConnectionState " + b + " 1 2 1", "updateDeviceConnectionState " + b + " 2 2 1");
        state = 0;
        expect("its session ends", empty, "updateDeviceConnectionState " + b + " 0 2 1");
        quiet("near, but done");
        new File(dir, "carplay_rfcomm_active").delete();
        state = 1;
        expect("asks again", "updateDiscoveredDevices [" + b + " Other " + B + " 2 6] 1");
        service.connectDevice(a, 2);
        expect("not there", off);
        inHmi.remove(A);
        waitFor("deleted in the HMI", () -> read("wireless_policy.conf").indexOf(A) < 0);
        TtSettings.set(TtSettings.WIRELESS, false);
        expect("switched off again", empty);
        if (ended != 1) throw new AssertionError("sessions ended: " + ended);
        for (File f : dir.listFiles()) f.delete();
        dir.delete();
        System.out.println("TtWirelessTest passed");
    }
}
