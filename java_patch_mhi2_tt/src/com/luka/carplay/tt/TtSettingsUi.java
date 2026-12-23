/*
 * TtSettingsUi - CarPlay settings on the TT: Connection manager -> Options -> "CarPlay settings". It takes the
 * place of the stock "About CarPlay" entry (drawer 2500001) and page (screen 2500140), as in
 * CarPlaySettingsUi, with only the switches the TT build has.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.tt;

import com.luka.carplay.connectivity.CarPlaySettingsUi;
import com.luka.carplay.framework.Log;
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
    private static final int TEXT_ROW = TEXT_TITLE + 1;            // label, hint of each row
    private static final int TEXT_CHOICE = TEXT_TITLE + 21;        // petrol, diesel
    public static final int MODEL_ROW = 2500600;
    private static final int INDEX_ROW = MODEL_ROW - 2500000;
    private static final int INTERNAL_ID_ROW = 2509960;

    private static final String[] SWITCHES = {
        TtSettings.RGI, TtSettings.DEST, TtSettings.VEHICLE, TtSettings.DIESEL, TtSettings.KEYS,
        TtSettings.CURSOR, TtSettings.COVER, TtSettings.CALLS
    };
    public static final int ROWS = SWITCHES.length;
    private static final int ROW_VEHICLE = 2;
    private static final int ROW_DIESEL = 3;
    private static final int ROW_CURSOR = 5;

    private static final String[] TEXTS = new String[TEXT_CHOICE + 2 - TEXT_TITLE];
    static {
        String[] rows = {
            "Route guidance", "Apple Maps turns in the cockpit. Reconnect the iPhone to apply.",
            "Share with Audi", "Send places from Apple Maps to Audi navigation. Reconnect the iPhone to apply.",
            "Car data to iPhone", "Speed, range, temperature, fuel warning. Reconnect the iPhone to apply.",
            "Engine", "Sent to the iPhone with the car data. Reconnect the iPhone to apply.",
            "CarPlay keys", "NAV, MEDIA and TEL open CarPlay. Hold a key for its Audi function.",
            "Touchpad cursor", "Move a cursor with the touchpad, press the knob to tap. Reconnect the iPhone to apply.",
            "Album art", "Song cover on the media tab. Reconnect the iPhone to apply.",
            "CarPlay calls", "Calls in the Virtual Cockpit. Reconnect the iPhone to apply."
        };
        TEXTS[0] = "CarPlay settings";
        System.arraycopy(rows, 0, TEXTS, TEXT_ROW - TEXT_TITLE, rows.length);
        TEXTS[TEXT_CHOICE - TEXT_TITLE] = "Petrol";
        TEXTS[TEXT_CHOICE + 1 - TEXT_TITLE] = "Diesel";
    }

    private static final ChoiceModel[] models = new ChoiceModel[ROWS];
    private static volatile MenuItemController dieselItem;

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

    /** What a click does: switch the file, then show what the file says. */
    static void select(ChoiceModel model, int row, int value) {
        boolean wanted = value != 0;
        boolean now = TtSettings.set(SWITCHES[row], wanted);
        model.setValue(now ? 1 : 0);
        Log.i(TAG, SWITCHES[row] + (now ? " on" : " off") + (now != wanted ? " (could not be saved)" : ""));
        if (row == ROW_VEHICLE) {
            MenuItemController item = dieselItem;
            if (item != null) item.setEnabled(now);
        }
        if (row == ROW_CURSOR) CursorPad.touchpadModeChanged();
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
            model.setValue(TtSettings.isOn(SWITCHES[row]) ? 1 : 0);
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
                if (row == ROW_DIESEL) {
                    item.setEnabled(TtSettings.isOn(TtSettings.VEHICLE));
                    dieselItem = item;
                }
                // The tools card may have switched it since the model was made.
                ChoiceModel model = models[row];
                if (model != null) model.setValue(TtSettings.isOn(SWITCHES[row]) ? 1 : 0);
            }
            CarPlaySettingsUi.updateScreenTitleAndBreadcrumb(screen, TEXT_TITLE, 0);
        }

        private MenuItemController createItem(int row, int terminal) {
            boolean combo = row == ROW_DIESEL;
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
                item.setTextIds(new int[] {TEXT_CHOICE, TEXT_CHOICE + 1});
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
