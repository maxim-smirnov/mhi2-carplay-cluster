/*
 * TtSettingsUi - CarPlay settings on the TT: Connection manager -> Options -> "CarPlay settings". It takes the
 * place of the stock "About CarPlay" entry (drawer 2500001) and page (screen 2500140), as in
 * CarPlaySettingsUi, with the switches the TT build has and luka's options for them.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import com.luka.carplay.connectivity.CarPlaySettingsUi;
import com.luka.carplay.framework.Log;
import com.luka.carplay.input.ConsoleKeyCarPlay;
import com.luka.carplay.input.CursorPad;
import de.audi.atip.base.IFrameworkAccess;
import de.audi.atip.hmi.IDrawerContextConnectivity;
import de.audi.atip.hmi.model.ChoiceModel;
import de.audi.atip.hmi.model.HMIModel;
import de.audi.atip.hmi.model.listener.DefaultChoiceListener;
import de.audi.atip.hmi.view.HMIView;
import de.audi.atip.hmi.view.IDrawerController;
import de.audi.atip.hmi.view.Screen;
import de.audi.atip.model.ConnectivityModelBank;
import de.audi.tghu.connectivity.hmi.evohighmmikombi.ConnectivityScreenFactory;
import de.audi.tghu.connectivity.hmi.evohighmmikombi.FontFactory;
import de.esolutions.hmi.widgets.audi.base.AbstractScreenWidget;
import de.esolutions.hmi.widgets.audi.base.AbstractWidget;
import de.esolutions.hmi.widgets.audi.base.StringUtility;
import de.esolutions.hmi.widgets.audi.base.widgets.AbstractWidgetController;
import de.esolutions.hmi.widgets.audi.evo.PropertyObject;
import de.esolutions.hmi.widgets.audi.evo.high.widgets.CompositeRendererHigh;
import de.esolutions.hmi.widgets.audi.evo.widgets.DrawerController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.InfolineController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.InfolineTimerController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.MenuController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.MenuItemController;
import de.esolutions.hmi.widgets.audi.evo.widgets.menu.MultiLineMenuItemController;
import java.util.List;

public final class TtSettingsUi {
    private static final String TAG = "TtSettings";

    private static final int DRAWER_CM_OPT = 2500001;
    private static final int SCREEN_ABOUT_CARPLAY = 2500140;
    private static final int EVENT_ABOUT_CARPLAY = 2500228;

    /* Ids of module 25 above everything the stock module and CarPlaySettingsUi use. */
    public static final int TEXT_TITLE = 2501600;
    private static final int TEXT_ROW = TEXT_TITLE + 1;            // label, hint of each row, then the choices
    public static final int MODEL_ROW = 2500600;
    private static final int INDEX_ROW = MODEL_ROW - 2500000;
    private static final int INTERNAL_ID_ROW = 2509960;

    /** One row: a switch (a file of TtSettings) or an option, which CarPlaySettingsUi stores. */
    private static class Row {
        final String file, label, hint;
        final String[] choices;     // null: a checkbox
        int textChoice;

        Row(String file, String label, String hint, String[] choices) {
            this.file = file;
            this.label = label;
            this.hint = hint;
            this.choices = choices;
        }

        int get() { return TtSettings.isOn(file) ? 1 : 0; }

        void set(int value) {
            boolean wanted = value != 0;
            boolean now = TtSettings.set(file, wanted);
            Log.i(TAG, file + (now ? " on" : " off") + (now != wanted ? " (could not be saved)" : ""));
        }

        boolean enabled() { return true; }
    }

    /** What a console key opens. "Media App" is missing: the MHI2Q hook fills in its URL. */
    private static final class KeyRow extends Row {
        private static final String[] LABELS = {"Off", "CarPlay Home", "Maps", "Now Playing", "Phone"};
        private static final int[] ACTIONS = {
            ConsoleKeyCarPlay.ACTION_OFF, ConsoleKeyCarPlay.ACTION_HOME, ConsoleKeyCarPlay.ACTION_MAPS,
            ConsoleKeyCarPlay.ACTION_NOWPLAYING, ConsoleKeyCarPlay.ACTION_PHONE
        };
        private final int key;

        KeyRow(int key) {
            super(null, ConsoleKeyCarPlay.keyName(key) + " key", key == ConsoleKeyCarPlay.KEY_MENU
                ? "Short press on the CarPlay screen (Off = Audi function)"
                : "Short press while CarPlay is connected (Off = Audi function)", LABELS);
            this.key = key;
        }

        int get() {
            int action = CarPlaySettingsUi.chosenKeyAction(key);
            for (int i = 0; i < ACTIONS.length; i++) if (ACTIONS[i] == action) return i;
            return 0;
        }

        void set(int value) { CarPlaySettingsUi.selectKeyAction(key, ACTIONS[value]); }

        boolean enabled() { return TtSettings.isOn(TtSettings.KEYS); }
    }

    private static final Row[] TABLE = {
        new Row(TtSettings.RGI, "Route guidance", "Apple Maps turns in the cockpit. Reconnect the iPhone to apply.", null),
        new Row(null, "Turn preview", "Show next turn, straight arrow, or nothing until near",
                new String[] {"Always next turn", "Follow road when far", "Hidden when far"}) {
            int get() {
                return CarPlaySettingsUi.isRgiFarHidden() ? CarPlaySettingsUi.RGI_FAR_HIDDEN
                    : CarPlaySettingsUi.isRgiFarStraight() ? CarPlaySettingsUi.RGI_FAR_STRAIGHT
                    : CarPlaySettingsUi.RGI_FAR_NEXT;
            }
            void set(int value) { CarPlaySettingsUi.selectRgiFar(value); }
            boolean enabled() { return TtSettings.isOn(TtSettings.RGI); }
        },
        new Row(null, "Preview timing", "When turns appear with Follow road or Hidden",
                new String[] {"Early", "Medium", "Late"}) {
            int get() { return CarPlaySettingsUi.getRgiFarTiming(); }
            void set(int value) { CarPlaySettingsUi.selectRgiFarTiming(value); }
            boolean enabled() {
                return TtSettings.isOn(TtSettings.RGI)
                    && (CarPlaySettingsUi.isRgiFarStraight() || CarPlaySettingsUi.isRgiFarHidden());
            }
        },
        new Row(TtSettings.DEST, "Share with Audi",
            "Send places from Apple Maps to Audi navigation. Reconnect the iPhone to apply.", null),
        new Row(null, "Shared place", "What to show after a place arrives",
                new String[] {"Audi navigation", "Stay in CarPlay"}) {
            int get() { return CarPlaySettingsUi.getDestSharingMode(); }
            void set(int value) { CarPlaySettingsUi.selectDestSharing(value); }
            boolean enabled() { return TtSettings.isOn(TtSettings.DEST); }
        },
        new Row(TtSettings.VEHICLE, "Car data to iPhone",
            "Speed, range, temperature, fuel warning. Reconnect the iPhone to apply.", null),
        new Row(TtSettings.DIESEL, "Engine", "Sent to the iPhone with the car data. Reconnect the iPhone to apply.",
                new String[] {"Petrol", "Diesel"}) {
            boolean enabled() { return TtSettings.isOn(TtSettings.VEHICLE); }
        },
        new Row(TtSettings.KEYS, "CarPlay keys", "The keys below open CarPlay screens", null),
        new KeyRow(ConsoleKeyCarPlay.KEY_MENU),
        new KeyRow(ConsoleKeyCarPlay.KEY_NAV),
        new KeyRow(ConsoleKeyCarPlay.KEY_MEDIA),
        new KeyRow(ConsoleKeyCarPlay.KEY_TEL),
        new KeyRow(ConsoleKeyCarPlay.KEY_RADIO),
        new Row(null, "Hold key for Audi function", "Hold a key to use its Audi function", null) {
            int get() { return CarPlaySettingsUi.isKeyHoldStock() ? 1 : 0; }
            void set(int value) { CarPlaySettingsUi.selectKeyHold(value); }
            boolean enabled() { return TtSettings.isOn(TtSettings.KEYS); }
        },
        new Row(TtSettings.CURSOR, "Touchpad cursor",
                "Move a cursor with the touchpad, press the knob to tap. Reconnect the iPhone to apply.", null) {
            void set(int value) {
                super.set(value);
                CursorPad.touchpadModeChanged();
            }
        },
        new Row(null, "Cursor speed", "Adjust touchpad cursor speed",
                new String[] {"Very slow", "Slow", "Normal", "Fast"}) {
            int get() { return CarPlaySettingsUi.getCursorSpeed(); }
            void set(int value) { CarPlaySettingsUi.selectCursorSpeed(value); }
            boolean enabled() { return TtSettings.isOn(TtSettings.CURSOR); }
        },
        new Row(TtSettings.COVER, "Album art", "Song cover on the media tab. Reconnect the iPhone to apply.", null),
        new Row(TtSettings.CALLS, "CarPlay calls", "Calls in the Virtual Cockpit. Reconnect the iPhone to apply.", null),
        new Row(TtSettings.SIRI, "Siri key", "A short press of the voice key opens Siri, not the Audi voice control.", null),
        new Row(TtSettings.WIRELESS, "Wireless CarPlay (test)",
            "Bluetooth part only, CarPlay does not start yet. Restart the MMI to apply.", null)
    };
    public static final int ROWS = TABLE.length;

    private static final String[] TEXTS;
    static {
        int n = 1 + 2 * ROWS;
        for (int i = 0; i < ROWS; i++) {
            TABLE[i].textChoice = TEXT_TITLE + n;
            if (TABLE[i].choices != null) n += TABLE[i].choices.length;
        }
        TEXTS = new String[n];
        TEXTS[0] = "CarPlay settings";
        for (int i = 0; i < ROWS; i++) {
            Row row = TABLE[i];
            TEXTS[1 + 2 * i] = row.label;
            TEXTS[2 + 2 * i] = row.hint;
            if (row.choices != null) {
                System.arraycopy(row.choices, 0, TEXTS, row.textChoice - TEXT_TITLE, row.choices.length);
            }
        }
    }

    private static final ChoiceModel[] models = new ChoiceModel[ROWS];
    private static final MenuItemController[] items = new MenuItemController[ROWS];

    private TtSettingsUi() {
    }

    public static ConnectivityModelBank newBank() {
        return new Bank();
    }

    public static ConnectivityScreenFactory newFactory(IFrameworkAccess framework) {
        return new Factory(framework);
    }

    /** The text of one of our ids, else null. */
    public static String text(int id) {
        int i = id - TEXT_TITLE;
        return i >= 0 && i < TEXTS.length ? TEXTS[i] : null;
    }

    /** What a click does: store the value, then show what is stored. */
    static void select(ChoiceModel model, int row, int value) {
        TABLE[row].set(value);
        model.setValue(TABLE[row].get());
        syncEnabled();
    }

    /** An option can be changed while its feature is on. */
    private static void syncEnabled() {
        for (int i = 0; i < ROWS; i++) {
            MenuItemController item = items[i];
            if (item != null) item.setEnabled(TABLE[i].enabled());
        }
    }

    static final class Bank extends ConnectivityModelBank {
        Bank() {
            if (this.models.length < INDEX_ROW + ROWS) {
                HMIModel[] grown = new HMIModel[INDEX_ROW + ROWS];
                System.arraycopy(this.models, 0, grown, 0, this.models.length);
                this.models = grown;
            }
            int n = this.modelIDs.length;
            int[] ids = new int[n + ROWS];
            System.arraycopy(this.modelIDs, 0, ids, 0, n);
            for (int i = 0; i < ROWS; i++) ids[n + i] = MODEL_ROW + i;
            this.modelIDs = ids;
        }

        protected synchronized void createModel(int index) {
            final int row = index - INDEX_ROW;
            if (row < 0 || row >= ROWS) {
                super.createModel(index);
                return;
            }
            if (this.models[index] != null) return;
            final ChoiceModel model = new ChoiceModel(MODEL_ROW + row);
            model.setChoiceListener(new DefaultChoiceListener() {
                public void itemSelected(int id, int value, int unused, int terminal) {
                    try {
                        select(model, row, value);
                    } catch (Throwable t) {
                        Log.w(TAG, "select: " + t);
                    }
                }
            });
            model.setValue(TABLE[row].get());
            this.models[index] = model;
            TtSettingsUi.models[row] = model;
        }
    }

    static final class Factory extends ConnectivityScreenFactory {
        Factory(IFrameworkAccess framework) {
            super(framework);
        }

        public String getText(int id) {
            String own = text(id);
            return own != null ? own : super.getText(id);
        }

        public int getTextStatus(int id) {
            return text(id) != null ? 8 : super.getTextStatus(id);
        }

        public String getAltText(int id) {
            String own = text(id);
            return own != null ? own : super.getAltText(id);
        }

        public int getAltTextStatus(int id) {
            return text(id) != null ? 8 : super.getAltTextStatus(id);
        }

        public IDrawerController[] getOptionDrawers(int terminal) {
            IDrawerController[] drawers = super.getOptionDrawers(terminal);
            for (int i = 0; drawers != null && i < drawers.length; i++) {
                if (drawers[i] instanceof DrawerController
                        && ((DrawerController) drawers[i]).getID() == DRAWER_CM_OPT) {
                    try {
                        showEntry((DrawerController) drawers[i]);
                    } catch (Throwable t) {
                        Log.w(TAG, "options entry: " + t);
                    }
                }
            }
            return drawers;
        }

        protected Screen createScreen(int id, int terminal) {
            Screen screen = super.createScreen(id, terminal);
            if (id != SCREEN_ABOUT_CARPLAY) return screen;
            try {
                buildPage((AbstractScreenWidget) screen, terminal);
                return screen;
            } catch (Throwable t) {
                Log.w(TAG, "settings page: " + t);
                return super.createScreen(id, terminal); // a fresh stock page
            }
        }

        /** Renames the stock entry and shows it always; stock ties it to a CarPlay session. */
        private static void showEntry(DrawerController drawer) {
            PropertyObject[] props = drawer.getPropertyObjects();
            for (int i = 0; i < props.length; i++) {
                if (props[i] == null || !(props[i].getWidget() instanceof MenuItemController)) continue;
                MenuItemController item = (MenuItemController) props[i].getWidget();
                if (item.getEvent() != EVENT_ABOUT_CARPLAY) continue;
                PropertyObject[] updated = new PropertyObject[props.length];
                System.arraycopy(props, 0, updated, 0, props.length);
                updated[i] = new PropertyObject(item, 1, -2, -2,
                    new int[] {IDrawerContextConnectivity.CONTEXT_CONNECTIVITY_CONNECTIVITY},
                    null, null, null, null);
                drawer.setPropertyObjects(updated);
                item.setLabelId(TEXT_TITLE);
                return;
            }
            Log.w(TAG, "no About CarPlay entry in the options");
        }

        private void buildPage(AbstractScreenWidget screen, int terminal) {
            MenuController menu = null;
            AbstractWidgetController main = (AbstractWidgetController) screen.getMainArea();
            for (int i = 0; menu == null && i < main.getChildrenSize(); i++) {
                if (main.getChild(i) instanceof MenuController) menu = (MenuController) main.getChild(i);
            }
            if (menu == null) throw new IllegalStateException("no menu on the page");

            List children = menu.getChildren();
            for (int i = children.size() - 1; i >= 0; i--) {
                Object row = children.get(i);
                if (row instanceof MenuItemController || row instanceof MultiLineMenuItemController) {
                    menu.remove((AbstractWidget) row);
                }
            }
            InfolineTimerController timer = menu.getInfolineTimer();
            if (timer != null) timer.setStartTimerAutomatically(true);
            InfolineController infoline = menu.getInfoline();
            if (infoline != null && infoline.getInfolineRenderer() != null) {
                infoline.getInfolineRenderer().setAutoWrap(StringUtility.WRAP_MODE_STANDARD);
            }
            for (int row = 0; row < ROWS; row++) {
                MenuItemController item = createItem(row, terminal);
                addView(screen, MODEL_ROW + row, item);
                menu.addWithPosition(item, row);
                items[row] = item;
                // The tools card may have switched it since the model was made.
                ChoiceModel model = models[row];
                if (model != null) model.setValue(TABLE[row].get());
            }
            syncEnabled();
            CarPlaySettingsUi.updateScreenTitleAndBreadcrumb(screen, TEXT_TITLE, 0);
        }

        private MenuItemController createItem(int row, int terminal) {
            String[] choices = TABLE[row].choices;
            boolean combo = choices != null;
            MenuItemController item = new MenuItemController();
            CompositeRendererHigh renderer = new CompositeRendererHigh(item);
            item.setRenderer(renderer);
            item.setModelID(MODEL_ROW + row);
            if (combo) {
                renderer.setFonts(FontFactory.getFonts(4, terminal, this.getFramework()));
                int[] bitmaps = new int[44]; // as in the stock combo boxes
                for (int i = 0; i < 42; i++) bitmaps[i] = 127;
                bitmaps[42] = 129;
                bitmaps[43] = 332;
                item.setBitmaps(bitmaps);
                int[] texts = new int[choices.length];
                for (int i = 0; i < texts.length; i++) texts[i] = TABLE[row].textChoice + i;
                item.setTextIds(texts);
            } else {
                item.setMapping(new int[][] {{0}, {1}});
            }
            item.setLabelId(TEXT_ROW + 2 * row);
            item.setInfolineTextIdEnabled(TEXT_ROW + 2 * row + 1);
            item.setHasInfolineDisclaimer(false);
            item.setGlassplateInsetsBottom(6);
            item.setGlassplateInsetsTop(6);
            item.setInternalID(INTERNAL_ID_ROW + row);
            item.setType(combo ? MenuItemController.TYPE_COMBO_BOX : MenuItemController.TYPE_CHECKBOX);
            item.setWidgetID(1);
            return item;
        }

        /** Ties the row to its model; the screen wants the ids in ascending order. */
        private static void addView(AbstractScreenWidget screen, int modelId, HMIView item) {
            int[] ids = screen.getViewIDs();
            int n = ids != null ? ids.length : 0;
            int at = 0;
            while (at < n && ids[at] < modelId) at++;
            int[] newIds = new int[n + 1];
            HMIView[][] views = new HMIView[n + 1][];
            for (int i = 0; i <= n; i++) {
                newIds[i] = i == at ? modelId : ids[i < at ? i : i - 1];
                views[i] = i == at ? new HMIView[] {item} : screen.findViews(newIds[i]);
            }
            screen.setViews(newIds, views);
        }
    }
}
