package com.luka.carplay.tt;

import com.luka.carplay.core.CarPlayApp;
import com.luka.carplay.input.CursorPad;
import de.audi.app.terminalmode.ITerminalModeConfiguration;
import de.audi.app.terminalmode.dsi.carplay.DSICarplaySafe;
import de.audi.atip.base.IFrameworkAccess;
import de.audi.atip.hmi.HMIService;
import de.audi.atip.hmi.HMITerminal;
import de.audi.atip.hmi.IRootWindow;
import de.audi.atip.hmi.event.EventDispatcher;
import de.audi.atip.hmi.event.TouchEvent;
import de.audi.atip.hmi.modelaccess.VirtualButtonModelGUI;
import de.audi.atip.hmi.view.*;
import java.io.File;
import java.io.FileWriter;
import java.lang.reflect.*;
import java.util.ArrayList;
import java.util.List;

/* The touchpad cursor on the TT: 720x360 CarPlay at 360,105 on the cockpit, window 97 moved by the display manager. */
public final class TtCursorTest {
    static final List<String> screen = new ArrayList<String>(), touches = new ArrayList<String>(), dpad = new ArrayList<String>();
    static final long[] clock = {1000L};
    static int context = 78, pad = 1024;

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what + "\n screen " + screen + "\n touches " + touches + "\n dpad " + dpad);
    }

    static Object zero(Method m) {
        Class<?> t = m.getReturnType();
        return t == boolean.class ? (Object) false : t == int.class ? (Object) 0 : t == long.class ? (Object) 0L : null;
    }

    static <T> T mock(Class<T> c, final InvocationHandler h) {
        return c.cast(Proxy.newProxyInstance(c.getClassLoader(), new Class[]{c}, (p, m, a) -> {
            Object r = h == null ? null : h.invoke(p, m, a);
            return r != null ? r : zero(m);
        }));
    }

    static VirtualButtonModelGUI model;

    static void finger(int phase, int x, int y) {
        clock[0] += 30;
        int[] ids = {TouchEvent.TOUCH_PAD_PRESSED, TouchEvent.TOUCH_PAD_MOVED_ABS, TouchEvent.TOUCH_PAD_RELEASED};
        TouchEvent e = new TouchEvent(null, ids[phase], clock[0], 0, x, y, phase == 2 ? 0 : 1);
        if (phase == 0) CursorPad.touchPadPressed(model, x, y, 0, e);
        else if (phase == 1) CursorPad.touchPadPositionMoved(model, 0, 0, x, y, 0, e);
        else CursorPad.touchPadReleased(model, x, y, 0, e);
    }

    static void slide() {
        finger(0, 300, 500);
        for (int x = 320; x <= 480; x += 20) finger(1, x, 500);
        finger(2, 480, 500);
    }

    static void ready(File file, String pid) throws Exception {
        file.delete();
        if (pid != null) { FileWriter w = new FileWriter(file); w.write(pid + "\n"); w.close(); }
        TtCursor.setPaths(file.getPath(), file.getParent());
    }

    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("tt-cursor", null);
        check(dir.delete() && new File(dir, "42").mkdirs(), "dir");
        TtSettings.setDir(dir.getPath());
        File ready = new File(dir, "ready");
        ready(ready, "42");

        final Screen carplay = mock(Screen.class, (p, m, a) -> m.getName().equals("getID") ? (Object) 3200000 : null);
        final IDisplayManager dm = mock(IDisplayManager.class, (p, m, a) -> {
            if (m.getName().equals("getCurrentContextID")) return context;
            if (m.getName().equals("setOpacity")) screen.add("opacity " + a[0] + " " + a[2]);
            if (m.getName().equals("setCropping")) {
                check(a[0].equals(97) && a[1].equals(0) && a[2].equals(0) && a[4].equals(128) && a[5].equals(128)
                    && a[8].equals(128) && a[9].equals(128), "cropping");
                screen.add((a[3].equals(0) ? "rest " : "pressed ") + ((Integer) a[6] + 64) + " " + ((Integer) a[7] + 64));
            }
            return null;
        });
        final EventDispatcher events = mock(EventDispatcher.class, null);
        final HMIService hmi = mock(HMIService.class, (p, m, a) -> {
            String n = m.getName();
            if (n.equals("getDisplayManager")) return dm;
            if (n.equals("getEventDispatcher")) return events;
            if (n.equals("getRootWindow")) return mock(IRootWindow.class, (q, k, b) -> k.getName().equals("getCurrentScreen") ? carplay : null);
            if (n.equals("getScreenManager")) return mock(IScreenManager.class, (q, k, b) -> k.getName().equals("getCurrentConnectedScreen") ? carplay : null);
            if (n.equals("getPopupManager")) return mock(IPopupManager.class, null);
            if (n.equals("getHMITerminal")) return mock(HMITerminal.class, (q, k, b) ->
                k.getName().equals("getPartialPopupManager") ? mock(IPartialPopupManager.class, null) : null);
            return null;
        });
        IFrameworkAccess fw = mock(IFrameworkAccess.class, (p, m, a) -> m.getName().equals("getHMIService") ? hmi
            : m.getName().equals("getMonotonicTime") ? (Object) clock[0] : m.getName().equals("getKombiType") ? (Object) 4 : null);
        ITerminalModeConfiguration config = mock(ITerminalModeConfiguration.class, (p, m, a) -> {
            String n = m.getName();
            return n.equals("hasTouchpad") ? (Object) true : n.startsWith("getTouchPadResolution") ? (Object) pad
                : n.equals("getScreenOffsetX") ? (Object) 360 : n.equals("getScreenOffsetY") ? (Object) 105
                : n.equals("getWindowResolutionX") ? (Object) 720 : n.equals("getWindowResolutionY") ? (Object) 360 : null;
        });
        DSICarplaySafe dsi = mock(DSICarplaySafe.class, (p, m, a) -> {
            if (!m.getName().equals("postTouchEvent")) return null;
            check(a[0].equals(1), "touch source");
            org.dsi.ifc.carplay.TouchEvent t = ((org.dsi.ifc.carplay.TouchEvent[]) a[2])[0];
            touches.add(a[1] + " " + t.getX() + " " + t.getY());
            return null;
        });
        model = mock(VirtualButtonModelGUI.class, (p, m, a) -> {
            if (m.getName().equals("getID")) return 3200037;
            if (m.getName().startsWith("touchPad")) dpad.add(m.getName());
            return null;
        });
        Field active = CarPlayApp.class.getDeclaredField("active");
        active.setAccessible(true);
        active.setBoolean(null, true);

        // Off, or a touchpad of another size: no touchscreen for the phone, the pad stays a D-pad.
        check(!CursorPad.start(fw, config, dsi), "started while off");
        TtSettings.set(TtSettings.CURSOR, true);
        pad = 256;
        check(!CursorPad.start(fw, config, dsi), "started on a 256 pad");
        slide();
        check(screen.isEmpty() && touches.isEmpty() && dpad.size() == 11, "off");
        dpad.clear();

        // On: hidden at first, then the ring follows the finger inside the CarPlay area.
        pad = 1024;
        check(CursorPad.start(fw, config, dsi), "not started");
        check(screen.toString().equals("[opacity 97 0]"), "not hidden at the start");
        for (int ctx = 78; ctx <= 157; ctx += 79) {     // alone, and with the KDK in front
            context = ctx;
            screen.clear();
            slide();
            check(dpad.isEmpty() && screen.size() > 3, "no cursor in context " + ctx);
            check(ctx != 78 || screen.contains("opacity 97 100"), "not faded in");
            for (String s : screen) {
                if (!s.startsWith("rest ")) continue;
                String[] f = s.split(" ");
                int x = Integer.parseInt(f[1]), y = Integer.parseInt(f[2]);
                check(x >= 360 && x < 1080 && y >= 105 && y < 465, "outside CarPlay: " + s);
            }
        }

        // The knob taps under the ring, in CarPlay pixels, and shows the pressed ring.
        String at = screen.get(screen.size() - 1);
        clock[0] += 500;
        touches.clear();
        check(CursorPad.knobKey(dsi, true), "press not taken");
        check(screen.get(screen.size() - 1).startsWith("pressed "), "pressed ring");
        clock[0] += 80;
        check(CursorPad.knobKey(dsi, false), "release not taken");
        String[] f = at.split(" ");
        String xy = (Integer.parseInt(f[1]) - 360) + " " + (Integer.parseInt(f[2]) - 105);
        check(touches.get(0).equals("1 " + xy) && touches.get(touches.size() - 1).equals("0 " + xy), "tap at " + xy);

        // Turning the knob hides it, and the knob selects again.
        CursorPad.stockInput(dsi);
        check(screen.get(screen.size() - 1).equals("opacity 97 0"), "not hidden by the knob");
        check(!CursorPad.knobKey(dsi, true) && !CursorPad.knobKey(dsi, false), "hidden cursor took the knob");

        // Another screen, a dead or missing window, the switch turned off: back to the stock path.
        clock[0] += 1000;
        context = 1;
        slide();
        check(dpad.size() == 11, "taken outside CarPlay");
        context = 78;
        for (String pid : new String[]{"43", null}) {
            dpad.clear();
            ready(ready, pid);
            slide();
            check(dpad.size() == 11, "no D-pad without a window");
        }
        ready(ready, "42");
        dpad.clear();
        clock[0] += 1000;
        slide();
        check(dpad.isEmpty() && !screen.get(screen.size() - 1).equals("opacity 97 0"), "cursor not back");
        TtSettings.set(TtSettings.CURSOR, false);
        CursorPad.touchpadModeChanged();
        check(screen.get(screen.size() - 1).equals("opacity 97 0"), "not hidden by the switch");
        slide();
        check(dpad.size() == 11, "no D-pad after switching off");

        ready.delete();
        new File(dir, "42").delete();
        dir.delete();
        System.out.println("TT touchpad cursor PASS");
    }
}
