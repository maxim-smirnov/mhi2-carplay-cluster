/*
 * Activator - stock class of the TT, rebuilt to put the CarPlay settings page into the connection manager.
 * Falls back to the stock menu when the page cannot be set up.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package de.audi.tghu.connectivity.hmi;

import com.luka.carplay.tt.TtSettingsUi;
import de.audi.atip.activator.AbstractHMIActivator;
import de.audi.atip.hmi.HMIConditionBank;
import de.audi.atip.hmi.view.AbstractScreenFactory;
import de.audi.atip.model.ConnectivityModelBank;
import de.audi.tghu.connectivity.hmi.evohighmmikombi.ConnectivityConditionBank;
import de.audi.tghu.connectivity.hmi.evohighmmikombi.ConnectivityScreenFactory;

public class Activator extends AbstractHMIActivator {
    private ConnectivityScreenFactory instance = null;
    private ConnectivityConditionBank conditionBank;

    public Activator() {
        super(25, "Connectivity", System.getProperty("variant.skin", "EvoHighMMIKombi"), newBank());
    }

    private static ConnectivityModelBank newBank() {
        try {
            return TtSettingsUi.newBank();
        } catch (Throwable t) {
            return new ConnectivityModelBank();
        }
    }

    protected synchronized AbstractScreenFactory getScreenFactory() {
        if (this.instance == null) {
            try {
                this.instance = TtSettingsUi.newFactory(this.getFramework());
            } catch (Throwable t) {
                this.instance = new ConnectivityScreenFactory(this.getFramework());
            }
        }
        return this.instance;
    }

    public HMIConditionBank getConditionBank() {
        if (this.conditionBank == null) {
            this.conditionBank = new ConnectivityConditionBank((ConnectivityScreenFactory) this.getScreenFactory());
        }
        return this.conditionBank;
    }
}
