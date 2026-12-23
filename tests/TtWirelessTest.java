package com.luka.carplay.tt;

import com.luka.carplay.core.EarlyMode;
import de.esolutions.fw.util.commons.job.*;
import java.io.DataInputStream;
import java.io.File;
import java.io.OutputStream;
import java.lang.reflect.Proxy;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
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
                for (Device d : (Device[]) a) s.append(" [").append(d.deviceID).append(' ').append(d.connectionType).append(' ').append(d.connectionMethod).append(']');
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
                        if (q[0] != 'C' || q[5] != 6 || (q[12] & 255 | q[13] << 8) != 5000) throw new AssertionError("request");
                        while (slow) Thread.sleep(20);
                        // 2: not started yet, the receiver answers without a state and hangs up.
                        out.write(state == 2 ? new byte[]{'C', 'P', 'R', 'A', 2, 1, 0, 0}
                            : new byte[]{'C', 'P', 'R', 'A', 2, 0, 0, 0, (byte) state, 0, 0, 0});
                        if (state == 2) break;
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

    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("wireless", "");
        dir.delete();
        dir.mkdir();
        TtSettings.setDir(dir.getPath());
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

        state = 1;
        Thread.sleep(1300);
        expect("switched off");
        TtSettings.set(TtSettings.WIRELESS, true);
        service.setNotification(DSISmartphoneIntegration.ATTR_SWAPSTATUS, link);
        Thread.sleep(1300);
        expect("the HMI still starts");
        service.setNotification(new int[]{1, 2, 4}, link);
        integrator.clear();
        expect("phone on the hotspot", "updateDiscoveredDevices [7100 2 6] 1");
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
        service.connectDevice(TtWireless.ID, 2);
        expect("connect", "updateDeviceConnectionState 7100 1 2 1", "updateDeviceConnectionState 7100 2 2 1");
        service.disconnectDevice(TtWireless.ID);
        expect("disconnect", "updateDeviceConnectionState 7100 0 2 1");
        if (!integrator.isEmpty()) throw new AssertionError("Integrator asked: " + integrator);

        link.updateDiscoveredDevices(new Device[]{stick}, 1);
        expect("next to another phone", "updateDiscoveredDevices [2 1 8] [7100 2 6] 1");
        link.updateDiscoveredDevices(new Device[]{usb}, 1);
        expect("the cable wins", "updateDiscoveredDevices [1 1 4] 1");
        service.connectDevice(1, 2);
        service.disconnectDevice(1);
        if (!integrator.equals(Arrays.asList("connectDevice 1 2", "disconnectDevice 1"))) throw new AssertionError(integrator.toString());
        EarlyMode.sessionEnded();
        Thread.sleep(1300);
        if (EarlyMode.hold(now, () -> { })) throw new AssertionError("the cable needs no waiting");
        link.updateDeviceConnectionState(1, 2, 2, 1);
        link.updateDiscoveredDevices(null, 0);
        expect("passed on", "updateDeviceConnectionState 1 2 2 1", "updateDiscoveredDevices null 0");
        link.updateDiscoveredDevices(new Device[0], 1);
        expect("cable gone", "updateDiscoveredDevices [7100 2 6] 1");

        slow = true;
        Thread.sleep(4500);
        slow = false;
        Thread.sleep(1300);
        expect("a late answer changes nothing");

        state = -1;
        expect("receiver ended", "updateDeviceConnectionState 7100 0 2 1", "updateDiscoveredDevices 1");
        state = 2;
        Thread.sleep(1300);
        state = 0;
        Thread.sleep(1300);
        expect("no phone");
        state = 3;
        expect("back again", "updateDiscoveredDevices [7100 2 6] 1");
        TtSettings.set(TtSettings.WIRELESS, false);
        expect("switched off again", "updateDeviceConnectionState 7100 0 2 1", "updateDiscoveredDevices 1");
        dir.delete();
        System.out.println("TtWirelessTest passed");
    }
}
