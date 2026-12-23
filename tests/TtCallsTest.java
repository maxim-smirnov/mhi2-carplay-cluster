/*
 * TtCallsTest - CarPlay calls on the TT: stock until the switch is on when CarPlay connects, then
 * call state from the capture library only.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
import com.luka.carplay.bus.CarplayBus;
import com.luka.carplay.telephony.GatedPhoneListener;
import com.luka.carplay.telephony.GatedPhoneService;
import com.luka.carplay.tt.TtSettings;
import de.audi.atip.interapp.combi.bap.phone.CombiBAPServicePhone;
import de.audi.atip.interapp.combi.bap.phone.CombiBAPServicePhoneListener;
import de.audi.atip.interapp.combi.bap.phone.data.CombiBAPCallInfo;
import de.audi.atip.interapp.combi.bap.phone.data.CombiBAPCallState;
import de.audi.atip.interapp.combi.bap.phone.data.FsgSetup;
import java.io.File;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import org.dsi.ifc.carplay.CallState;

public final class TtCallsTest {
    static final int CARPLAY = 5;
    static final int FLASH = 20;

    static CombiBAPCallState[] states;
    static CombiBAPCallInfo[] infos;
    static int connectionType;
    static int stockAccepts;

    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static void bus(GatedPhoneService service, String text) throws Exception {
        Method m = GatedPhoneService.class.getDeclaredMethod("setBusCalls", new Class[] {CarplayBus.Data.class});
        m.setAccessible(true);
        byte[] b = text.getBytes("UTF-8");
        m.invoke(service, new Object[] {CarplayBus.parseText(b, b.length)});
    }

    static String call(int status) {
        return "c.n:i:1\nc.0.id:s:A\nc.0.num:s:+15551\nc.0.name:s:Alice\nc.0.st:i:" + status + "\nc.0.dir:i:0\n";
    }

    static void connect(GatedPhoneService service, int type) {
        service.updateFsgSetup(new FsgSetup.Builder().setMobileConnectionType(type).build());
    }

    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("ttcalls", "");
        dir.delete();
        TtSettings.setDir(dir.getPath());
        ClassLoader loader = TtCallsTest.class.getClassLoader();
        CombiBAPServicePhone real = (CombiBAPServicePhone) Proxy.newProxyInstance(loader,
            new Class[] {CombiBAPServicePhone.class}, new InvocationHandler() {
                public Object invoke(Object proxy, Method method, Object[] a) {
                    String m = method.getName();
                    if (m.equals("updateCallStates")) states = (CombiBAPCallState[]) a[0];
                    if (m.equals("updateCallInfo")) infos = (CombiBAPCallInfo[]) a[0];
                    if (m.equals("updateFsgSetup")) connectionType = ((FsgSetup) a[0]).getMobileConnectionType();
                    return null;
                }
            });
        CombiBAPServicePhoneListener listener = GatedPhoneListener.wrap(
            (CombiBAPServicePhoneListener) Proxy.newProxyInstance(loader,
                new Class[] {CombiBAPServicePhoneListener.class}, new InvocationHandler() {
                    public Object invoke(Object proxy, Method method, Object[] a) {
                        if (method.getName().equals("acceptCall")) stockAccepts++;
                        return null;
                    }
                }));
        GatedPhoneService service = new GatedPhoneService(real);

        /* Off: the stock values and the stock answers, also while a call rings. */
        CombiBAPCallState[] stock = new CombiBAPCallState[7];
        connect(service, CARPLAY);
        check(connectionType == CARPLAY, "off: connection type is stock's");
        service.updateCallStates(stock, false);
        check(states == stock, "off: stock call states pass");
        bus(service, call(3));
        check(states == stock, "off: our calls stay out");
        listener.acceptCall();
        check(stockAccepts == 1, "off: accept goes to stock");
        check(!GatedPhoneService.dropStockPhoneKey(FLASH, 0), "off: the phone key goes to stock");
        check(!GatedPhoneService.dropStockPhoneKey(FLASH, 1), "off: its release too");
        bus(service, "c.n:i:0\n");

        /* Switched on during a session: the capture library starts with the next one. */
        check(TtSettings.set(TtSettings.CALLS, true), "switch saved");
        connect(service, CARPLAY);
        listener.acceptCall();
        check(stockAccepts == 2, "on: not before the phone reconnects");

        connect(service, 0);
        connect(service, CARPLAY);
        check(connectionType != CARPLAY, "on: the cockpit gets a phone it can show calls for");
        bus(service, call(3));
        check(states[0].getCallState() == 1 && states[0].isCallOptionAcceptCallEnabled(), "on: ringing");
        check("Alice".equals(infos[0].getPbName()), "on: caller");
        /* What the driver makes of the same call: held. */
        GatedPhoneService.onCarPlayCalls(new CallState[] {new CallState("+15551", "Alice", 2, 1, "A")});
        check(states[0].getCallState() == 1, "on: the driver's call state is ignored");
        check(GatedPhoneService.dropStockPhoneKey(FLASH, 0), "on: no second press while the cockpit answers");
        check(GatedPhoneService.dropStockPhoneKey(FLASH, 1), "on: nor its release");
        listener.acceptCall();
        check(stockAccepts == 2, "on: accept goes to CarPlay");
        bus(service, call(1));
        check(states[0].isCallOptionCallHoldEnabled(), "on: active");

        /* Switched off during a session: ours until the phone reconnects, then stock. */
        TtSettings.set(TtSettings.CALLS, false);
        connect(service, CARPLAY);
        check(GatedPhoneService.hasActiveCalls(), "off: the running call stays");
        connect(service, 0);
        check(states == stock, "off: stock call states are back");
        connect(service, CARPLAY);
        check(connectionType == CARPLAY && !GatedPhoneService.hasActiveCalls(), "off again");

        dir.delete();
        TtSettings.setDir(null);
        System.out.println("TtCallsTest OK");
        System.exit(0);
    }
}
