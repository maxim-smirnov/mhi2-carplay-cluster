/*
 * TtWireless - the phones on the hotspot in the HMI's list of phones.
 *
 * The HMI learns about phones from the Smartphone Integrator, which only knows the cable. This
 * sits between the two (SmartphoneDsiPatch puts it there): a phone that wants CarPlay over
 * Wi-Fi, or has it, is added to the list, connected over WLAN, and the HMI's connect and
 * disconnect requests for it are answered here. Everything else passes through. Like the
 * Integrator, this reports nothing until the HMI asks for the list: a phone shown while the HMI
 * still starts is never offered.
 *
 * Each phone has its own entry, with its Bluetooth address and the name it gave itself, so the
 * HMI remembers the user's choice per phone. One the user disconnected or did not answer for yet
 * stays in the list while it is near and connects when it is picked there. A phone with CarPlay on the cable takes over
 * from the wireless one, which comes back when the cable is out. In between the HMI has to let
 * go of the first phone: it turns down a phone that appears while another is still active.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import com.luka.carplay.core.CarPlayApp;
import com.luka.carplay.core.EarlyMode;
import com.luka.carplay.framework.Log;
import de.audi.app.terminalmode.IContext;
import de.audi.app.terminalmode.SmartphoneManager;
import de.audi.app.terminalmode.device.IDeviceListListener;
import de.audi.app.terminalmode.device.IDeviceManager;
import de.audi.app.terminalmode.device.TMDevice;
import de.audi.app.terminalmode.device.TMDeviceID;
import de.audi.app.terminalmode.smartphone.SPIServiceState;
import de.audi.atip.utils.generics.GIterator;
import de.audi.atip.utils.generics.GList;
import de.audi.atip.utils.reactive.properties.Property;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.InterruptedIOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Set;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.smartphoneintegration.Constants;
import org.dsi.ifc.smartphoneintegration.DSISmartphoneIntegration;
import org.dsi.ifc.smartphoneintegration.DSISmartphoneIntegrationListener;
import org.dsi.ifc.smartphoneintegration.Device;

public final class TtWireless implements DSISmartphoneIntegrationListener, Runnable {
    private static final String TAG = "TtWireless";
    /** The first wireless phone, the next ones count on. The Integrator starts at 1. */
    static final int ID = 7100;
    /** For a phone the daemon did not name. */
    private static final String UNNAMED = "carplay-wireless";
    private static final int CARPLAY = Constants.CONNECTIONMETHOD_CARPLAY | Constants.CONNECTIONMETHOD_CARPLAYVERIFIED;
    private static final int VALID = 1;
    private static final int POLL_MS = 1000, SWITCH_POLL_MS = 200;
    /** How long a disconnected phone stays without a sign of it: it is back within seconds. */
    static int stayMs = 60000;
    /** A picked phone has this long to appear; the HMI gives up after 30 seconds. */
    static int pickMs = 25000;
    /** The longest wait for the HMI to let go of a phone that is gone. */
    static int switchMs = 10000;
    /** The HMI does not tell when it is done with a phone; this long after its last sign it is. */
    static int settleMs = 3000;
    /** The receiver answers 0 for nobody, 1 when a phone asks for CarPlay and 2 when it has it. */
    private static final int NOBODY = 0, SESSION = 2;
    /** In wireless/receiver_bridge/protocol.h. Without a generation the answer to STATUS is this state. */
    private static final byte DRAIN = 4, STATUS = 6;
    static int port = 57343;

    /** Answers in a row that may come late, 2 seconds each. */
    private static final int LATE_MAX = 5;

    private static TtWireless instance;
    /** Tests only: a stand-in. */
    static Hmi stock = new Hmi();

    private static final class Phone {
        final String key;
        final int id;
        String name;

        Phone(String key, int id) {
            this.key = key;
            this.id = id;
        }
    }

    private final DSISmartphoneIntegrationListener hmi;
    private final TtPhones files = new TtPhones();
    private final List phones = new ArrayList();
    /** Known phones the HMI has in its list. */
    private final Set listed = new HashSet();
    private volatile boolean asked;
    private volatile boolean cable;
    private Device[] wired = new Device[0];
    private Device[] reported = new Device[0];

    /** The one wireless phone that can be in the list. */
    private Phone phone;
    private boolean wanted;
    private boolean connected;
    /** In the list for the user to answer, which can take longer than the daemon asks. */
    private boolean offered;
    /** The HMI does not want it now. */
    private volatile boolean declined;
    private boolean unsaved;
    private long stayUntil, pickUntil, switchSince, lastActive = -settleMs;
    private long time = 1, wall = System.currentTimeMillis();

    private int late, lastState;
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
                int state = this.asked && on ? this.receiverState(STATUS) : NOBODY;
                // The HMI let go of the phone, but the phone still has its session.
                if (state == SESSION && this.declined) this.receiverState(DRAIN);
                synchronized (this) {
                    this.update(on, state);
                    this.wait(this.switchSince != 0 ? SWITCH_POLL_MS : POLL_MS);
                }
            } catch (InterruptedException e) {
                return;
            } catch (Throwable t) {
                Log.w(TAG, "watcher", t);
                try {
                    Thread.sleep(POLL_MS);
                } catch (InterruptedException e) {
                    return;
                }
            }
        }
    }

    /** NOBODY too while the receiver is not running: it ends with every session. */
    private int receiverState(byte request) {
        boolean late = false;
        try {
            if (this.socket == null) {
                Socket s = new Socket();
                this.socket = s;
                s.connect(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), port), 1000);
                s.setSoTimeout(2000);
            }
            this.socket.getOutputStream().write(new byte[]{'C', 'P', 'R', 'X', 2, request, 0, 0, 0, 0, 0, 0,
                (byte) (5000 & 255), (byte) (5000 >> 8), 0, 0});
            byte[] answer = new byte[12];
            DataInputStream in = new DataInputStream(this.socket.getInputStream());
            in.readFully(answer, 0, 8);
            this.late = 0;
            if (request != STATUS) return this.lastState;
            if (answer[5] == 0) {
                in.readFully(answer, 8, 4);
                return this.lastState = answer[8];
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
        if (!late) this.lastState = NOBODY;
        return this.lastState;
    }

    // ---- The list --------------------------------------------------------------------------

    /** Milliseconds that pass over the unit setting its clock. */
    private long now() {
        long wall = System.currentTimeMillis(), passed = wall - this.wall;
        this.wall = wall;
        if (passed > 0 && passed < 15000) this.time += passed;
        return this.time;
    }

    private Phone phone(String key) {
        if (key == null) key = UNNAMED;
        for (Iterator i = this.phones.iterator(); i.hasNext(); ) {
            Phone p = (Phone) i.next();
            if (p.key.equals(key)) return p;
        }
        Phone p = new Phone(key, ID + this.phones.size());
        this.phones.add(p);
        return p;
    }

    private synchronized void update(boolean on, int state) {
        long now = this.now();
        boolean wanted = false;
        if (state != NOBODY && this.connected) {
            // Another phone may ask meanwhile. It has to wait.
            wanted = true;
        } else if (state != NOBODY) {
            Phone asks = this.phone(this.files.wanted());
            if (asks != this.phone && this.pickUntil == 0) {
                this.phone = asks;
                this.declined = false;
                this.offered = false;
            }
            wanted = asks == this.phone;
        }
        if (wanted != this.wanted) {
            this.wanted = wanted;
            Log.i(TAG, (wanted ? "phone wants CarPlay: " : "phone gone: ") + this.phone.key);
            if (!wanted) EarlyMode.sessionEnded();
        }
        if (wanted && !this.connected) this.offered = true;
        if (!on) {
            this.offered = false;
            this.declined = false;
            this.pickUntil = 0;
        }
        if (this.pickUntil != 0) {
            if (wanted && this.isShown()) {
                this.accept();
            } else if (now > this.pickUntil) {
                Log.i(TAG, "picked phone did not come");
                this.pickUntil = 0;
                this.declined = true;
                this.stayUntil = 0;
                this.state(Constants.CONNECTIONSTATE_DISCONNECTED);
            }
        }
        if (this.declined && wanted) this.stayUntil = now + stayMs;
        this.remember();
        this.activeAddress(now);
        this.report(false);
    }

    /** Is the phone here, as far as the list goes? */
    private boolean isPresent() {
        return this.phone != null && (this.wanted || this.pickUntil != 0
            || this.declined && this.now() < this.stayUntil
            || (this.declined || this.offered) && this.files.isNear(this.phone.key));
    }

    private void report(boolean always) {
        boolean cable = false;
        for (int i = 0; i < this.wired.length; ++i) cable |= isCarPlay(this.wired[i]);
        this.cable = cable;
        List all = new ArrayList();
        for (int i = 0; i < this.wired.length; ++i) all.add(this.wired[i]);
        if (!cable && this.isPresent()) {
            this.phone.name = this.files.name(this.phone.key);
            all.add(new Device(this.phone.id, this.phone.name, Constants.CONNECTIONTYPE_WLAN, this.phone.key, CARPLAY));
        }
        if (this.mustWait(all)) {
            for (Iterator i = all.iterator(); i.hasNext(); ) {
                Device d = (Device) i.next();
                if (isCarPlay(d) && !this.isReported(d)) i.remove();
            }
        }
        if (always || !this.isReported(all)) {
            this.reported = (Device[]) all.toArray(new Device[all.size()]);
            this.hmi.updateDiscoveredDevices(this.reported, VALID);
        }
        if (this.connected && !this.isShown()) {
            // After the list: the HMI waits for this only once it knows that the phone is gone.
            this.connected = false;
            this.state(Constants.CONNECTIONSTATE_DISCONNECTED);
        }
    }

    /** A new CarPlay phone while the HMI still ends CarPlay with one that is gone. */
    private boolean mustWait(List all) {
        boolean isNew = false, busy = false;
        for (Iterator i = all.iterator(); i.hasNext(); ) {
            Device d = (Device) i.next();
            isNew |= isCarPlay(d) && !this.isReported(d);
        }
        long now = this.now();
        if (isNew) {
            String active = this.activeAddress(now);
            busy = now - this.lastActive < settleMs;
            for (Iterator i = all.iterator(); active != null && i.hasNext(); ) {
                if (active.equals(((Device) i.next()).deviceAddress)) busy = false;
            }
        }
        if (!busy) this.switchSince = 0;
        else if (this.switchSince == 0) this.switchSince = now;
        return busy && now - this.switchSince < switchMs;
    }

    private String activeAddress(long now) {
        String active = stock.activeAddress();
        if (active != null || stock.isServiceRunning()) this.lastActive = now;
        return active;
    }

    private static boolean isCarPlay(Device d) {
        return d != null && (d.connectionMethod & CARPLAY) != 0;
    }

    private boolean isReported(Device d) {
        for (int i = 0; i < this.reported.length; ++i) {
            if (this.reported[i] == d) return true;
            if (d != null && this.reported[i] != null && d.deviceID == this.reported[i].deviceID && d.deviceAddress != null
                && d.deviceAddress.equals(this.reported[i].deviceAddress)) return true;
        }
        return false;
    }

    private boolean isReported(List all) {
        if (all.size() != this.reported.length) return false;
        for (int i = 0; i < this.reported.length; ++i) {
            Device d = (Device) all.get(i);
            if (!this.isReported(d)) return false;
            if (d != this.reported[i] && this.isPhone(d.deviceID) && !this.phone.name.equals(this.reported[i].deviceName)) return false;
        }
        return true;
    }

    private boolean isPhone(int id) {
        return this.phone != null && this.phone.id == id;
    }

    private boolean isShown() {
        for (int i = 0; i < this.reported.length; ++i) {
            if (this.reported[i] != null && this.isPhone(this.reported[i].deviceID)) return true;
        }
        return false;
    }

    /** Keeps the files the daemon goes by, on this thread: they are on the flash. */
    private void remember() {
        if (this.unsaved && this.phone != null) {
            this.unsaved = false;
            if (this.connected) this.files.used(this.phone.key);
            else if (this.declined && stock.isRefused(this.phone.key)) this.files.refused(this.phone.key);
        }
        String[] known = this.files.known();
        for (int i = 0; i < known.length; ++i) {
            if (stock.lists(known[i])) {
                this.listed.add(known[i]);
            } else if (this.listed.remove(known[i])) {
                Log.i(TAG, "deleted in the HMI: " + known[i]);
                this.files.forget(known[i]);
            }
        }
    }

    // ---- The HMI's requests ----------------------------------------------------------------

    private void state(int state) {
        this.hmi.updateDeviceConnectionState(this.phone.id, state, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
    }

    /** The HMI answers with startService, which opens the receiver for the phone. */
    private void accept() {
        this.pickUntil = 0;
        this.connected = true;
        this.offered = false;
        this.unsaved = true;
        this.state(Constants.CONNECTIONSTATE_CONNECTED);
        this.state(Constants.CONNECTIONSTATE_STARTED);
    }

    private synchronized void connect(int id) {
        if (!this.isPhone(id) || !this.isShown()) {
            this.hmi.updateDeviceConnectionState(id, Constants.CONNECTIONSTATE_DISCONNECTED, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
            return;
        }
        this.declined = false;
        if (this.wanted) {
            Log.i(TAG, "HMI connects");
            this.accept();
        } else {
            Log.i(TAG, "HMI connects, looking for the phone");
            this.pickUntil = this.now() + pickMs;
            this.files.pick(this.phone.key);
        }
        this.notifyAll();
    }

    private synchronized void disconnect(int id) {
        Log.i(TAG, "HMI disconnects");
        if (this.isPhone(id)) {
            this.connected = false;
            this.declined = true;
            this.unsaved = true;
            this.pickUntil = 0;
            this.stayUntil = this.now() + stayMs;
        }
        this.hmi.updateDeviceConnectionState(id, Constants.CONNECTIONSTATE_DISCONNECTED, Constants.CONNECTIONMETHOD_CARPLAY, VALID);
    }

    /** What the HMI knows about its phones. */
    static class Hmi implements IDeviceListListener {
        private IDeviceManager from;
        private volatile Set addresses = new HashSet();

        /** Told of every change but not when the HMI ends, which empties the list as well. */
        public void updateDeviceList(GList devices) {
            Set now = new HashSet();
            for (GIterator i = devices.iterator(); i.hasNext(); ) now.add(((TMDevice) i.next()).getUniqueID().address);
            this.addresses = now;
        }

        boolean lists(String address) {
            IContext context = CarPlayApp.context();
            IDeviceManager all = context != null ? context.getDeviceManager() : null;
            if (all != null && all != this.from) {
                this.from = all;
                all.addDeviceListListener(this);
            }
            return this.addresses.contains(address);
        }

        String activeAddress() {
            TMDevice active = CarPlayApp.activeDevice();
            return active != null && active.isValid() ? active.getUniqueID().address : null;
        }

        boolean isServiceRunning() {
            IContext context = CarPlayApp.context();
            if (context == null) return false;
            // Null while no phone is active.
            Property state = context.getSmartphoneDSIManager().getSmartphoneProperties().getPropertySPIServiceState();
            return state != null && state.get() != null && state.get() != SPIServiceState.NOT_STARTED;
        }

        /** "No", with the choice remembered. */
        boolean isRefused(String address) {
            if (!this.lists(address)) return false;
            TMDevice d = this.from.control(new TMDeviceID(address, SmartphoneManager.SmartphoneType.CARPLAY)).getTmDevice();
            return d.isStoreUserAcceptState() && d.userAcceptState().is(TMDevice.UserAcceptState.NATIVE_SELECTED);
        }
    }

    // ---- From the Integrator ---------------------------------------------------------------

    public synchronized void updateDiscoveredDevices(Device[] devices, int valid) {
        if (valid != VALID) {
            this.hmi.updateDiscoveredDevices(devices, valid);
            return;
        }
        this.wired = devices != null ? devices : new Device[0];
        this.report(true);
        this.notifyAll();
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
            if (id >= ID) this.wireless.connect(id);
            else this.real.connectDevice(id, method);
        }

        public void disconnectDevice(int id) {
            if (id >= ID) this.wireless.disconnect(id);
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
