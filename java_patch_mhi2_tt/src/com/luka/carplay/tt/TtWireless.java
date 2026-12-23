/*
 * TtWireless - shows the phone on the hotspot to the HMI.
 *
 * The HMI learns about phones from the Smartphone Integrator, which only knows the cable. This
 * sits between the two (SmartphoneDsiPatch puts it there): while a phone wants CarPlay over
 * Wi-Fi or has it, the list of phones gets one more, connected over WLAN, and the HMI's connect
 * and disconnect requests for it are answered here. Everything else passes through. Like the
 * Integrator, this reports nothing until the HMI asks for the list: a phone shown while the HMI
 * still starts is never offered. A phone with CarPlay on the cable hides the wireless one.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import com.luka.carplay.core.EarlyMode;
import com.luka.carplay.framework.Log;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.InterruptedIOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.smartphoneintegration.Constants;
import org.dsi.ifc.smartphoneintegration.DSISmartphoneIntegration;
import org.dsi.ifc.smartphoneintegration.DSISmartphoneIntegrationListener;
import org.dsi.ifc.smartphoneintegration.Device;

public final class TtWireless implements DSISmartphoneIntegrationListener, Runnable {
    private static final String TAG = "TtWireless";
    /** The Integrator numbers its phones from 1. */
    static final int ID = 7100;
    private static final String ADDRESS = "carplay-wireless";
    private static final int CARPLAY = Constants.CONNECTIONMETHOD_CARPLAY | Constants.CONNECTIONMETHOD_CARPLAYVERIFIED;
    private static final int VALID = 1;
    private static final int POLL_MS = 1000;
    /** STATUS in wireless/receiver_bridge/protocol.h; without a generation the receiver answers whether there is a phone. */
    private static final byte[] STATUS = {'C', 'P', 'R', 'X', 2, 6, 0, 0, 0, 0, 0, 0,
        (byte) (5000 & 255), (byte) (5000 >> 8), 0, 0};
    static int port = 57343;

    /** Answers in a row that may come late, 2 seconds each. */
    private static final int LATE_MAX = 5;

    private static TtWireless instance;

    private final DSISmartphoneIntegrationListener hmi;
    private volatile boolean asked;
    private Device[] wired = new Device[0];
    private volatile boolean cable;
    private boolean present;
    private int late;
    private boolean shown;
    private Socket socket;

    private TtWireless(DSISmartphoneIntegrationListener hmi) {
        this.hmi = hmi;
    }

    /** The listener the HMI registers with the Integrator. */
    public static synchronized DSISmartphoneIntegrationListener listener(DSISmartphoneIntegrationListener hmi) {
        try {
            instance = new TtWireless(hmi);
            Thread thread = new Thread(instance, TAG);
            thread.setDaemon(true);
            thread.start();
            return instance;
        } catch (Throwable t) {
            Log.e(TAG, "not started", t);
            return hmi;
        }
    }

    /** The Integrator as the HMI calls it. */
    public static synchronized DSISmartphoneIntegration service(DSISmartphoneIntegration real) {
        return instance != null && real != null ? new Service(real, instance) : real;
    }

    // ---- The receiver ----------------------------------------------------------------------

    public void run() {
        for (;;) {
            try {
                boolean on = TtSettings.isOn(TtSettings.WIRELESS);
                EarlyMode.set(on && !this.cable);
                setPresent(this.asked && on && hasPhone());
                Thread.sleep(POLL_MS);
            } catch (InterruptedException e) {
                return;
            } catch (Throwable t) {
                Log.w(TAG, "watcher", t);
            }
        }
    }

    /** False too while the receiver is not running: it ends with every session. */
    private boolean hasPhone() {
        boolean late = false;
        try {
            if (this.socket == null) {
                Socket s = new Socket();
                this.socket = s;
                s.connect(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), port), 1000);
                s.setSoTimeout(2000);
            }
            this.socket.getOutputStream().write(STATUS);
            byte[] answer = new byte[12];
            DataInputStream in = new DataInputStream(this.socket.getInputStream());
            in.readFully(answer, 0, 8);
            this.late = 0;
            if (answer[5] == 0) {
                in.readFully(answer, 8, 4);
                return answer[8] != 0;
            }
        } catch (InterruptedIOException e) {
            // A busy unit answers late, which does not mean that the phone is gone.
            late = ++this.late < LATE_MAX;
        } catch (IOException e) {
            // The receiver is not there, or closed the connection.
            this.late = 0;
        }
        try {
            this.socket.close();
        } catch (IOException e) {
            // Nothing left to close.
        }
        this.socket = null;
        return late && this.present;
    }

    synchronized void setPresent(boolean now) {
        if (now == this.present) return;
        this.present = now;
        if (!now) EarlyMode.sessionEnded();
        Log.i(TAG, now ? "phone connected" : "phone gone");
        if (!now && this.shown) this.hmi.updateDeviceConnectionState(ID, Constants.CONNECTIONSTATE_DISCONNECTED, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
        this.report(VALID);
    }

    private void report(int valid) {
        boolean cable = false;
        for (int i = 0; i < this.wired.length; ++i) {
            cable |= this.wired[i] != null && (this.wired[i].connectionMethod & CARPLAY) != 0;
        }
        this.cable = cable;
        this.shown = this.present && !cable;
        Device[] all = this.wired;
        if (this.shown) {
            all = new Device[this.wired.length + 1];
            System.arraycopy(this.wired, 0, all, 0, this.wired.length);
            all[this.wired.length] = new Device(ID, "iPhone", Constants.CONNECTIONTYPE_WLAN, ADDRESS, CARPLAY);
        }
        this.hmi.updateDiscoveredDevices(all, valid);
    }

    synchronized void connect() {
        if (!this.shown) return;
        Log.i(TAG, "HMI connects");
        // The HMI answers with startService, which opens the receiver for the phone.
        this.hmi.updateDeviceConnectionState(ID, Constants.CONNECTIONSTATE_CONNECTED, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
        this.hmi.updateDeviceConnectionState(ID, Constants.CONNECTIONSTATE_STARTED, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
    }

    synchronized void disconnect() {
        Log.i(TAG, "HMI disconnects");
        this.hmi.updateDeviceConnectionState(ID, Constants.CONNECTIONSTATE_DISCONNECTED, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
    }

    // ---- From the Integrator ---------------------------------------------------------------

    public synchronized void updateDiscoveredDevices(Device[] devices, int valid) {
        if (valid == VALID) this.wired = devices != null ? devices : new Device[0];
        if (valid == VALID) this.report(valid);
        else this.hmi.updateDiscoveredDevices(devices, valid);
    }

    public void updateDeviceConnectionState(int id, int state, int method, int valid) {
        this.hmi.updateDeviceConnectionState(id, state, method, valid);
    }

    public void responseFactorySettings(int mode, boolean done) {
        this.hmi.responseFactorySettings(mode, done);
    }

    public void updateSWaPStatus(int status, int valid) {
        this.hmi.updateSWaPStatus(status, valid);
    }

    public void updateUSBResetActive(boolean active, int valid) {
        this.hmi.updateUSBResetActive(active, valid);
    }

    public void updateAppConnectContextRequested(boolean requested, int valid) {
        this.hmi.updateAppConnectContextRequested(requested, valid);
    }

    public void asyncException(int code, String message, int request) {
        this.hmi.asyncException(code, message, request);
    }

    // ---- To the Integrator -----------------------------------------------------------------

    private static final class Service implements DSISmartphoneIntegration {
        private final DSISmartphoneIntegration real;
        private final TtWireless wireless;

        Service(DSISmartphoneIntegration real, TtWireless wireless) {
            this.real = real;
            this.wireless = wireless;
        }

        public void connectDevice(int id, int method) {
            if (id == ID) this.wireless.connect();
            else this.real.connectDevice(id, method);
        }

        public void disconnectDevice(int id) {
            if (id == ID) this.wireless.disconnect();
            else this.real.disconnectDevice(id);
        }

        public void requestFactorySettings(int mode) {
            this.real.requestFactorySettings(mode);
        }

        public void requestAppConnectContextActive(boolean active) {
            this.real.requestAppConnectContextActive(active);
        }

        public void setNotification(int[] attributes, DSIListener listener) {
            this.real.setNotification(attributes, listener);
            for (int i = 0; attributes != null && i < attributes.length; ++i) this.asked(attributes[i]);
        }

        public void setNotification(int attribute, DSIListener listener) {
            this.real.setNotification(attribute, listener);
            this.asked(attribute);
        }

        public void setNotification(DSIListener listener) {
            this.real.setNotification(listener);
            this.asked(ATTR_DISCOVEREDDEVICES);
        }

        private void asked(int attribute) {
            if (attribute == ATTR_DISCOVEREDDEVICES) this.wireless.asked = true;
        }

        public void clearNotification(int[] attributes, DSIListener listener) {
            this.real.clearNotification(attributes, listener);
        }

        public void clearNotification(int attribute, DSIListener listener) {
            this.real.clearNotification(attribute, listener);
        }

        public void clearNotification(DSIListener listener) {
            this.real.clearNotification(listener);
        }
    }
}
