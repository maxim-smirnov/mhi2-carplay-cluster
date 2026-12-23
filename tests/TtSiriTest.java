/*
 * TtSiriTest - the Siri key on the TT: stock with the switch off, luka's SDSCombiPatchTest with it on,
 * and key presses through the TT's own SDSHMIListener.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
import com.luka.carplay.tt.TtSettings;
import de.audi.app.sdsmanager.AppSDSManager;
import de.audi.app.sdsmanager.SDSHMIListener;
import de.audi.app.sdsmanager.SDSManagerBaseActivator;
import de.audi.app.sdsmanager.apps.SDSAdapter;
import de.audi.app.sdsmanager.apps.terminalmode.TerminalModeSDSHandler;
import de.audi.app.terminalmode.dsi.carplay.ICarplayDSIController;
import de.audi.app.terminalmode.dsi.carplay.SiriAction;
import de.audi.app.terminalmode.smartphone.carplay.CarPlaySpeechRequestHandler;
import de.audi.app.sdsmanager.common.ISDSMapping;
import de.audi.app.sdsmanager.dsi.MobileSpeechRecognitionHandler;
import de.audi.app.sdsmanager.dsi.SpeechTTSHandler;
import de.audi.atip.interapp.ISDSKeyInterceptor;
import de.audi.atip.interapp.terminalmode.TerminalModeAppState;
import de.audi.atip.interapp.terminalmode.TerminalModeDevice;
import de.audi.atip.log.LogChannel;
import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import sun.misc.Unsafe;

public final class TtSiriTest {
    static final int SPEECH = 3, VOICE_KEY = 1400001;

    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static Object call(String name, Class<?>[] types, Object... args) throws Throwable {
        Method m = SDSCombiPatchTest.class.getDeclaredMethod(name, types);
        m.setAccessible(true);
        try {
            return m.invoke(null, args);
        } catch (InvocationTargetException e) {
            throw e.getCause();
        }
    }

    static TerminalModeDevice carPlay(boolean active) throws Throwable {
        return (TerminalModeDevice) call("device", new Class<?>[] {boolean.class, int.class},
            Boolean.valueOf(active), Integer.valueOf(TerminalModeDevice.CONN_METHOD_CARPLAY));
    }

    static void off() throws Throwable {
        TerminalModeSDSHandler handler = new TerminalModeSDSHandler();
        handler.updateActiveDeviceState(carPlay(true));
        check(!handler.isTerminalModeSpeechActive(), "off: a short press stays with the Audi voice control");
        check(!TerminalModeSDSHandler.shouldSuppressCombiCheck(true, (byte) 0, handler), "off: stock messages");
        handler.updateAppStates(new TerminalModeAppState[] {new TerminalModeAppState(SPEECH, true)});
        check(handler.isTerminalModeSpeechActive(), "off: a press while Siri listens ends it, as in stock");
        check(!TerminalModeSDSHandler.isCombiSdsActive(), "off: the cockpit's voice state is stock's");

        final List<SiriAction> sent = new ArrayList<SiriAction>();
        CarPlaySpeechRequestHandler speech = new CarPlaySpeechRequestHandler(null,
            (ICarplayDSIController) Proxy.newProxyInstance(TtSiriTest.class.getClassLoader(),
                new Class<?>[] {ICarplayDSIController.class}, (p, m, a) -> {
                    if (m.getName().equals("requestSIRIAction")) sent.add((SiriAction) a[0]);
                    return null;
                }));
        SiriAction start = SiriAction.SIRIACTION_START, stop = SiriAction.SIRIACTION_STOP;
        speech.prewarm();
        speech.cancelPrewarm();
        speech.prewarm();
        speech.startSpeechSession();
        speech.pttReleasedAfterLongPress();
        speech.abortActiveSpeechSession();
        check(sent.equals(Arrays.asList(SiriAction.SIRIACTION_PREWARM, stop, SiriAction.SIRIACTION_PREWARM,
            start, stop, start, stop)), "off: stock requests, got " + sent);

        /* Works at once, in both directions. */
        TtSettings.set(TtSettings.SIRI, true);
        handler.updateAppStates(new TerminalModeAppState[0]);
        check(handler.isTerminalModeSpeechActive(), "on: the next short press goes to Siri");
        handler.updateAppStates(new TerminalModeAppState[] {new TerminalModeAppState(SPEECH, true)});
        check(TerminalModeSDSHandler.isCombiSdsActive(), "on: the cockpit knows of Siri");
        TtSettings.set(TtSettings.SIRI, false);
        handler.updateAppStates(new TerminalModeAppState[0]);
        check(!handler.isTerminalModeSpeechActive() && !TerminalModeSDSHandler.isCombiSdsActive(), "off again");
    }

    static void put(Object to, String name, Object value) throws Exception {
        Class<?> type = to.getClass().getName().startsWith("de.") ? to.getClass() : to.getClass().getSuperclass();
        Field f = type.getDeclaredField(name);
        f.setAccessible(true);
        f.set(to, value);
    }

    /** The Audi voice engine, with no session. */
    static final class IdleEngine extends SDSAdapter {
        IdleEngine() { super(null, null, null, null, null, null, null, null); }
        public boolean isPttRunning() { return false; }
        public boolean isSDSEnding() { return false; }
        public boolean isSDSPaused() { return false; }
    }

    /** An instance without its constructor, locks filled in. */
    static Object bare(Class<?> type) throws Exception {
        Field f = Unsafe.class.getDeclaredField("theUnsafe");
        f.setAccessible(true);
        Object o = ((Unsafe) f.get(null)).allocateInstance(type);
        Class<?> stock = type.getName().startsWith("de.") ? type : type.getSuperclass();
        for (Field each : stock.getDeclaredFields()) {
            if (each.getType() == Object.class) put(o, each.getName(), new Object());
        }
        return o;
    }

    /** One short press; returns where the stock key code sent it. */
    static String press(SDSHMIListener keys, List<String> went) {
        went.clear();
        try {
            keys.keyReleased(VOICE_KEY, 0, 0);
        } catch (NullPointerException e) {
            /* The first step of an Audi session; there is no engine behind it here. */
            if (!e.getStackTrace()[0].getMethodName().equals("changeTracingStatus")) throw e;
            went.add("audi");
        }
        return went.toString();
    }

    static void keys() throws Throwable {
        final List<String> went = new ArrayList<String>();
        LogChannel log = new LogChannel() {
            public void log(int a, String s, Object c, Object d, Object e, Object f,
                            long g, long h, long i, int j, Throwable k) { }
            public void log(int a, int s, Object c, Object d, Object e, Object f,
                            long g, long h, long i, int j, Throwable k) { }
        };
        AppSDSManager manager = (AppSDSManager) bare(AppSDSManager.class);
        put(manager, "lc", log);
        List<Object> phone = new ArrayList<Object>();
        phone.add(Proxy.newProxyInstance(TtSiriTest.class.getClassLoader(),
            new Class<?>[] {ISDSKeyInterceptor.class}, (p, m, a) -> {
                went.add(m.getName());
                return null;
            }));
        put(manager, "sdsKeyListeners", phone);
        SDSManagerBaseActivator.setMapping((ISDSMapping) Proxy.newProxyInstance(
            TtSiriTest.class.getClassLoader(), new Class<?>[] {ISDSMapping.class}, (p, m, a) -> Integer.valueOf(0)));
        TerminalModeSDSHandler handler = new TerminalModeSDSHandler();
        SDSHMIListener keys = (SDSHMIListener) bare(SDSHMIListener.class);
        put(keys, "lc", log);
        put(keys, "sdsManager", manager);
        put(keys, "sdsAdapter", bare(IdleEngine.class));
        put(keys, "ttsHandler", bare(SpeechTTSHandler.class));
        put(keys, "mobileSRHandler", bare(MobileSpeechRecognitionHandler.class));
        put(keys, "terminalModeSDSHandler", handler);
        Field first = SDSHMIListener.class.getDeclaredField("firstPTTProcessed");
        first.setAccessible(true);
        first.setBoolean(null, true);
        System.setProperty("externalSDS", "true");     /* as in the TT's lsd.sh */

        String audi = "[audi]", siri = "[pttReleasedAfterShortPress]";
        for (int on = 0; on < 2; on++) {
            TtSettings.set(TtSettings.SIRI, on == 1);
            handler.updateActiveDeviceState(carPlay(false));
            handler.updateAppStates(new TerminalModeAppState[0]);
            String got = press(keys, went);
            check(got.equals(audi), "no phone, switch " + on + ": " + got);
            handler.updateActiveDeviceState(carPlay(true));
            got = press(keys, went);
            check(got.equals(on == 1 ? siri : audi), "CarPlay, switch " + on + ": " + got);
            handler.updateAppStates(new TerminalModeAppState[] {new TerminalModeAppState(SPEECH, true)});
            got = press(keys, went);
            check(got.equals(siri), "Siri listening, switch " + on + ": " + got);
        }
        handler.updateAppStates(new TerminalModeAppState[0]);
    }

    static void on() throws Throwable {
        TtSettings.set(TtSettings.SIRI, true);
        Class<?>[] none = new Class<?>[0];
        call("testTerminalModePolicy", none);
        call("testCarPlayShortPressTapTiming", none);
        /* Its last part is about SDSAdapter, which stays stock on the TT. */
        try {
            call("testPatchedSdsHmiListenerAndAdapter", none);
            check(false, "SDSAdapter is not stock");
        } catch (AssertionError e) {
            check(String.valueOf(e.getMessage()).startsWith("RVC disable must clear"), e.getMessage());
        }
    }

    public static void main(String[] args) throws Throwable {
        File dir = File.createTempFile("ttsiri", "");
        dir.delete();
        TtSettings.setDir(dir.getPath());
        off();
        keys();
        on();
        TtSettings.set(TtSettings.SIRI, false);
        dir.delete();
        System.out.println("TT Siri key PASS");
        System.exit(0);
    }
}
