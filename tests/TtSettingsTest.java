package com.luka.carplay.tt;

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
    static final String[] NAMES = {TtSettings.RGI, TtSettings.DEST, TtSettings.VEHICLE,
        TtSettings.DIESEL, TtSettings.KEYS, TtSettings.CURSOR,
        TtSettings.COVER, TtSettings.CALLS};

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

    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("tt-settings", null);
        check(dir.delete(), "dir");
        TtSettings.setDir(dir.getPath() + "/carplay_tt");
        IFrameworkAccess fw = framework();

        ConnectivityModelBank bank = TtSettingsUi.newBank();
        int stock = ((int[]) get(AbstractModelBank.class, new ConnectivityModelBank(), "modelIDs")).length;
        check(((int[]) get(AbstractModelBank.class, bank, "modelIDs")).length == stock + NAMES.length, "model ids");
        ChoiceModel[] models = new ChoiceModel[NAMES.length];
        for (int i = 0; i < NAMES.length; i++) {
            call(bank, "createModel", new Class[]{int.class}, 600 + i);
            models[i] = (ChoiceModel) ((Object[]) get(AbstractModelBank.class, bank, "models"))[600 + i];
            check(models[i].getID() == TtSettingsUi.MODEL_ROW + i && models[i].getValue() == 0, NAMES[i] + " not off");
        }

        AbstractScreenFactory factory = TtSettingsUi.newFactory(fw);
        MenuController menu = page(factory, true);
        for (int i = 0; i < menu.getChildren().size(); i++)
            check(!(menu.getChildren().get(i) instanceof MultiLineMenuItemController), "stock text still on the page");
        for (int i = 0; i < NAMES.length; i++)
            check(((MenuItemController) menu.getChildren().get(i)).isEnabled() == (i != 3), "enabled " + i);
        for (int i = 0; i < NAMES.length; i++) {
            MenuItemController item = (MenuItemController) menu.getChildren().get(i);
            check(item.getType() == (i == 3 ? MenuItemController.TYPE_COMBO_BOX : MenuItemController.TYPE_CHECKBOX), "type " + i);
            check(factory.getText(item.getLabelId()).length() > 0, "label " + i);

            models[i].itemSelected(1, 0);
            check(models[i].getValue() == 1 && TtSettings.isOn(NAMES[i]), NAMES[i] + " not switched on");
            check(new File(dir, "carplay_tt/" + NAMES[i]).isFile(), NAMES[i] + " file");
            for (int k = i + 1; k < NAMES.length; k++) check(!TtSettings.isOn(NAMES[k]), NAMES[k] + " switched too");
        }
        MenuItemController diesel = (MenuItemController) menu.getChildren().get(3);
        check(diesel.isEnabled(), "engine must follow car data");
        models[2].itemSelected(0, 0);
        check(!diesel.isEnabled() && !TtSettings.isOn(NAMES[2]) && models[2].getValue() == 0, "car data off");

        // Switched by the tools card: the next opening shows it.
        TtSettings.set(NAMES[0], false);
        page(factory, true);
        check(models[0].getValue() == 0, "stale value shown");

        // Nowhere to write: the row stays off.
        TtSettings.setDir("/dev/null/x");
        models[0].itemSelected(1, 0);
        check(models[0].getValue() == 0, "a failed write shows as on");

        // Fails after the stock text is gone from the page: a fresh stock page opens instead.
        String[] switches = (String[]) get(TtSettingsUi.class, null, "SWITCHES");
        switches[1] = null;
        menu = page(factory, false);
        switches[1] = NAMES[1];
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
        for (int i = 0; i < NAMES.length; i++) new File(dir, "carplay_tt/" + NAMES[i]).delete();
        new File(dir, "carplay_tt").delete();
        dir.delete();
        System.out.println("TT settings page PASS");
    }
}
