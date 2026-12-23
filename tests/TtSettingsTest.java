package com.luka.carplay.tt;

import com.luka.carplay.connectivity.CarPlaySettingsUi;
import com.luka.carplay.input.ConsoleKeyCarPlay;
import de.audi.atip.base.IFrameworkAccess;
import de.audi.atip.hmi.HMIService;
import de.audi.atip.hmi.event.EventDispatcher;
import de.audi.atip.hmi.model.AbstractModelBank;
import de.audi.atip.hmi.model.ChoiceModel;
import de.audi.atip.hmi.view.AbstractScreenFactory;
import de.audi.atip.hmi.view.IDrawerController;
import de.audi.atip.log.LogChannel;
import de.audi.atip.log.LogChannelFactory;
import de.audi.atip.model.ConnectivityModelBank;
import de.esolutions.hmi.widgets.audi.base.AbstractScreenWidget;
import de.esolutions.hmi.widgets.audi.base.AbstractWidget;
import de.esolutions.hmi.widgets.audi.base.widgets.AbstractWidgetController;
import de.esolutions.hmi.widgets.audi.evo.PropertyObject;
import de.esolutions.hmi.widgets.audi.evo.widgets.DrawerController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.MenuController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.MenuItemController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.MultiLineMenuItemController;
import java.io.File;
import java.lang.reflect.*;

/* The TT settings page on the TT's own stock screen and options drawer, without graphics. */
public final class TtSettingsTest {
    /* The switch of each row, null for an option. */
    static final String[] NAMES = {TtSettings.RGI, null, null, TtSettings.DEST, null, TtSettings.VEHICLE,
        TtSettings.DIESEL, TtSettings.KEYS, null, null, null, null, null, null, TtSettings.CURSOR, null,
        TtSettings.COVER, TtSettings.CALLS, TtSettings.SIRI, TtSettings.WIRELESS};
    static final int PREVIEW = 1, TIMING = 2, SHARED = 4, ENGINE = 6, KEYS = 7, MENU = 8, NAV = 9, MEDIA = 10,
        TEL = 11, RADIO = 12, HOLD = 13, CURSOR = 14, SPEED = 15;
    static final int[] CHOICES = {0, 3, 3, 0, 2, 0, 2, 0, 5, 5, 5, 5, 5, 0, 0, 4, 0, 0, 0, 0};
    static final int[] FIRST = {0, 0, 1, 0, 0, 0, 0, 0, 0, 2, 3, 4, 0, 1, 0, 2, 0, 0, 0, 0};

    static ChoiceModel[] models;
    static MenuController menu;

    static MenuItemController item(int row) { return (MenuItemController) menu.getChildren().get(row); }

    static void pick(int row, int value) {
        models[row].itemSelected(value, 0);
        check(models[row].getValue() == value, "row " + row + " shows " + models[row].getValue());
    }

    static void enabled(boolean on, int... rows) {
        for (int row : rows) check(item(row).isEnabled() == on, "row " + row + " enabled " + !on);
    }

    static void options() {
        enabled(false, PREVIEW, TIMING);
        pick(0, 1);
        enabled(true, PREVIEW);
        enabled(false, TIMING);
        pick(PREVIEW, 1);
        check(CarPlaySettingsUi.isRgiFarStraight(), "follow road");
        enabled(true, TIMING);
        pick(PREVIEW, 2);
        check(CarPlaySettingsUi.isRgiFarHidden(), "hidden");
        pick(TIMING, 2);
        check(CarPlaySettingsUi.getRgiFarTiming() == CarPlaySettingsUi.RGI_FAR_TIMING_LATE, "late");
        pick(PREVIEW, 0);
        enabled(false, TIMING);

        enabled(false, SHARED);
        pick(3, 1);
        enabled(true, SHARED);
        pick(SHARED, 1);
        check(CarPlaySettingsUi.getDestSharingMode() == CarPlaySettingsUi.DEST_SHARING_STAY_CARPLAY, "stay");

        enabled(false, MENU, NAV, MEDIA, TEL, RADIO, HOLD);
        pick(KEYS, 1);
        enabled(true, MENU, NAV, MEDIA, TEL, RADIO, HOLD);
        int[] keys = {ConsoleKeyCarPlay.KEY_MENU, ConsoleKeyCarPlay.KEY_NAV, ConsoleKeyCarPlay.KEY_MEDIA,
            ConsoleKeyCarPlay.KEY_TEL, ConsoleKeyCarPlay.KEY_RADIO};
        int[] actions = {ConsoleKeyCarPlay.ACTION_OFF, ConsoleKeyCarPlay.ACTION_HOME, ConsoleKeyCarPlay.ACTION_MAPS,
            ConsoleKeyCarPlay.ACTION_NOWPLAYING, ConsoleKeyCarPlay.ACTION_PHONE};
        for (int k = 0; k < keys.length; k++) {
            for (int a = 0; a < actions.length; a++) {
                pick(MENU + k, a);
                check(CarPlaySettingsUi.keyAction(keys[k]) == actions[a], "key " + k + " action " + a);
            }
        }
        pick(HOLD, 0);
        check(!CarPlaySettingsUi.isKeyHoldStock(), "hold off");
        pick(HOLD, 1);

        enabled(false, SPEED);
        pick(CURSOR, 1);
        enabled(true, SPEED);
        double before = CarPlaySettingsUi.cursorGain();
        pick(SPEED, 3);
        check(CarPlaySettingsUi.cursorGain() > before, "faster");
        pick(0, 0);
        pick(3, 0);
        pick(KEYS, 0);
        pick(CURSOR, 0);
        enabled(false, PREVIEW, TIMING, SHARED, MENU, NAV, MEDIA, TEL, RADIO, HOLD, SPEED);
        check(models[RADIO].getValue() == 4, "a choice is kept while the feature is off");
    }

    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static <T> T proxy(Class<T> c, InvocationHandler h) {
        return c.cast(Proxy.newProxyInstance(c.getClassLoader(), new Class[]{c}, h));
    }

    static Object call(Object target, String name, Class<?>[] types, Object... args) throws Exception {
        for (Class<?> c = target.getClass(); ; c = c.getSuperclass()) {
            try {
                Method m = c.getDeclaredMethod(name, types);
                m.setAccessible(true);
                return m.invoke(target, args);
            } catch (NoSuchMethodException e) {
                if (c == Object.class) throw e;
            }
        }
    }

    static Object get(Class<?> c, Object target, String name) throws Exception {
        Field f = c.getDeclaredField(name);
        f.setAccessible(true);
        return f.get(target);
    }

    static IFrameworkAccess framework() throws Exception {
        final LogChannel log = new LogChannel() {
            public void log(int a, String b, Object c, Object d, Object e, Object f, long g, long h, long i, int j, Throwable k) {}
            public void log(int a, int b, Object c, Object d, Object e, Object f, long g, long h, long i, int j, Throwable k) {}
        };
        final EventDispatcher events = proxy(EventDispatcher.class, (o, m, a) -> m.getReturnType() == boolean.class ? true : null);
        final HMIService hmi = proxy(HMIService.class, (o, m, a) -> m.getName().equals("getEventDispatcher") ? events
            : m.getReturnType() == int.class ? (Object) 0 : m.getReturnType() == boolean.class ? (Object) false : null);
        IFrameworkAccess fw = proxy(IFrameworkAccess.class, (o, m, a) -> {
            if (m.getName().equals("getLogChannel")) return log;
            if (m.getName().equals("getHMIService")) return hmi;
            if (m.getName().equals("getLanguageMgr")) return proxy(de.audi.atip.i18n.ILanguageManager.class, (x, n, b) ->
                n.getReturnType() == de.audi.atip.i18n.Language.class
                    ? new de.audi.atip.i18n.Language(-1, "en_US", "en", "English", 0, java.util.Locale.US) : null);
            return m.getReturnType() == int.class ? (Object) 1 : m.getReturnType() == boolean.class ? (Object) false : null;
        });
        AbstractWidget.setFrameworkAccess(fw);
        AbstractModelBank.initLogging(proxy(LogChannelFactory.class, (o, m, a) -> log));
        Field fonts = Class.forName("de.audi.tghu.connectivity.hmi.evohighmmikombi.FontFactory").getDeclaredField("fontArrays");
        fonts.setAccessible(true);
        Object[] arrays = (Object[]) Array.newInstance(fonts.getType().getComponentType(), 12);
        for (int i = 0; i < arrays.length; i++)
            arrays[i] = Array.newInstance(fonts.getType().getComponentType().getComponentType(), 8);
        fonts.set(null, arrays);
        return fw;
    }

    static MenuController page(Object factory, boolean ours) throws Exception {
        AbstractScreenWidget screen = (AbstractScreenWidget) call(factory, "createScreen",
            new Class[]{int.class, int.class}, 2500140, 0);
        AbstractWidgetController main = (AbstractWidgetController) screen.getMainArea();
        for (int i = 0; i < main.getChildrenSize(); i++)
            if (main.getChild(i) instanceof MenuController) {
                MenuController menu = (MenuController) main.getChild(i);
                for (int row = 0; ours && row < NAMES.length; row++)
                    check(screen.findViews(TtSettingsUi.MODEL_ROW + row)[0] == menu.getChildren().get(row), "view " + row);
                int[] ids = screen.getViewIDs();
                for (int k = 1; ids != null && k < ids.length; k++) check(ids[k - 1] < ids[k], "view ids not sorted");
                return menu;
            }
        throw new AssertionError("no menu");
    }

    /* Every text once, and a hint has to fit two lines. */
    static void texts(AbstractScreenFactory factory) {
        int n = 1;
        for (int i = 0; i < NAMES.length; i++) {
            check(factory.getText(TtSettingsUi.TEXT_TITLE + 2 * i + 2).length() <= 90, "hint " + i);
            n += 2 + CHOICES[i];
        }
        for (int i = 0; i < n; i++) check(TtSettingsUi.text(TtSettingsUi.TEXT_TITLE + i).length() > 0, "text " + i);
        check(TtSettingsUi.text(TtSettingsUi.TEXT_TITLE + n) == null, "number of texts");
    }

    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("tt-settings", null);
        check(dir.delete(), "dir");
        TtSettings.setDir(dir.getPath() + "/carplay_tt");
        IFrameworkAccess fw = framework();

        ConnectivityModelBank bank = TtSettingsUi.newBank();
        int stock = ((int[]) get(AbstractModelBank.class, new ConnectivityModelBank(), "modelIDs")).length;
        check(((int[]) get(AbstractModelBank.class, bank, "modelIDs")).length == stock + NAMES.length, "model ids");
        models = new ChoiceModel[NAMES.length];
        for (int i = 0; i < NAMES.length; i++) {
            call(bank, "createModel", new Class[]{int.class}, 600 + i);
            models[i] = (ChoiceModel) ((Object[]) get(AbstractModelBank.class, bank, "models"))[600 + i];
            check(models[i].getID() == TtSettingsUi.MODEL_ROW + i && models[i].getValue() == FIRST[i], "row " + i + " starts with " + models[i].getValue());
        }

        AbstractScreenFactory factory = TtSettingsUi.newFactory(fw);
        menu = page(factory, true);
        for (int i = 0; i < menu.getChildren().size(); i++)
            check(!(menu.getChildren().get(i) instanceof MultiLineMenuItemController), "stock text still on the page");
        for (int i = 0; i < NAMES.length; i++)
            check(item(i).isEnabled() == (NAMES[i] != null && i != ENGINE), "enabled " + i);
        options();
        for (int i = 0; i < NAMES.length; i++) {
            check(item(i).getType() == (CHOICES[i] > 0 ? MenuItemController.TYPE_COMBO_BOX
                : MenuItemController.TYPE_CHECKBOX), "type " + i);
            check(factory.getText(item(i).getLabelId()).length() > 0, "label " + i);
            if (NAMES[i] == null) continue;

            pick(i, 1);
            check(new File(dir, "carplay_tt/" + NAMES[i]).isFile(), NAMES[i] + " file");
            for (int k = i + 1; k < NAMES.length; k++)
                check(NAMES[k] == null || !TtSettings.isOn(NAMES[k]), NAMES[k] + " switched too");
        }
        enabled(true, ENGINE);
        pick(5, 0);
        enabled(false, ENGINE);
        texts(factory);

        // Switched by the tools card: the next opening shows it.
        TtSettings.set(NAMES[0], false);
        page(factory, true);
        check(models[0].getValue() == 0, "stale value shown");

        // Nowhere to write: the row stays off.
        TtSettings.setDir("/dev/null/x");
        models[0].itemSelected(1, 0);
        check(models[0].getValue() == 0, "a failed write shows as on");

        // Fails after the stock text is gone from the page: a fresh stock page opens instead.
        Object[] table = (Object[]) get(TtSettingsUi.class, null, "TABLE");
        Object kept = table[1];
        table[1] = null;
        menu = page(factory, false);
        table[1] = kept;
        int stockRows = 0;
        for (int i = 0; i < menu.getChildren().size(); i++) {
            check(!(menu.getChildren().get(i) instanceof MenuItemController), "a row of ours is left");
            if (menu.getChildren().get(i) instanceof MultiLineMenuItemController) stockRows++;
        }
        check(stockRows == 1, "no stock page after a failure");

        boolean found = false;
        IDrawerController[] drawers = factory.getOptionDrawers(0);
        for (int i = 0; i < drawers.length; i++) {
            if (!(drawers[i] instanceof DrawerController)) continue;
            PropertyObject[] props = ((DrawerController) drawers[i]).getPropertyObjects();
            for (int k = 0; k < props.length; k++) {
                if (!(props[k].getWidget() instanceof MenuItemController)) continue;
                MenuItemController item = (MenuItemController) props[k].getWidget();
                if (item.getEvent() != 2500228) continue;
                check(item.getLabelId() == TtSettingsUi.TEXT_TITLE && props[k].getVisibleCCID() == PropertyObject.CONDITION_TRUE
                    && props[k].getEnabledCCID() == PropertyObject.CONDITION_TRUE, "options entry");
                found = true;
            }
        }
        check(found, "no options entry");
        for (int i = 0; i < NAMES.length; i++) if (NAMES[i] != null) new File(dir, "carplay_tt/" + NAMES[i]).delete();
        new File(dir, "carplay_tt").delete();
        dir.delete();
        System.out.println("TT settings page PASS");
    }
}
