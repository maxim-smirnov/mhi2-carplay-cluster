/*
 * ClusterKDKHandlerImpl - stock KDK handler. TT change: while CarPlay route guidance runs (TtKdk), the KOMO view
 * counts as enabled and visible and route guidance as active, so on an MMI-in-cluster car the
 * stock HMI shows, places and animates the maneuver tile as it does for Audi navigation.
 * Standby still hides it. On other cars nothing changes.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package de.audi.tghu.navi.app.cluster;

import com.luka.carplay.tt.TtKdk;
import de.audi.atip.hmi.modelaccess.ChoiceModelApp;
import de.audi.atip.log.LogChannel;
import de.audi.atip.timer.DefaultTimerListener;
import de.audi.atip.timer.Timer;
import de.audi.tghu.navi.app.NavigationEnv;
import de.audi.tghu.navi.app.interapp.IViewSizeChangeHandler;
import de.audi.tghu.navi.app.util.Util;
import de.esolutions.fw.util.commons.Buffer;
import java.io.File;

public class ClusterKDKHandlerImpl implements ClusterKDKHandler, TtKdk.GuidanceListener {
    private static final String TT_OFF_MARKER = "/mnt/app/carplay_tt_nokdk";
    private static int Q7FPK_FALLBACK_TIMEOUT = -1;
    private final NavigationEnv env;
    private LogChannel logChannel;
    private boolean komoViewEnabled = false;
    private boolean komoViewVisible = false;
    private boolean rgActive = false;
    private boolean carplayRg = false;
    private boolean isInStandBy = false;
    private boolean clamp15 = true;
    private volatile boolean kdkAvailable = false;
    private volatile boolean kdkVisible = false;
    private volatile boolean expectedKdkVisibilityInTheFuture = false;
    private IViewSizeChangeHandler viewSizeChangeHandler;
    private ChoiceModelApp kdkControlModel;
    private CombiBAPListener combiBapListener;
    private final Object mutex = new Object();
    private final Timer fallbackTimer;

    public ClusterKDKHandlerImpl(NavigationEnv env, IViewSizeChangeHandler viewSizeChangeHandler, CombiBAPListener combiBapListener) {
        this.env = env;
        this.logChannel = env.getClusterLogChannel();
        this.viewSizeChangeHandler = viewSizeChangeHandler;
        this.combiBapListener = combiBapListener;
        viewSizeChangeHandler.addViewSizeChangedListener(this);
        this.kdkControlModel = env.getChoiceModel(1, 168);
        this.kdkControlModel.forceUpdate(true);
        this.kdkControlModel.resetHints();
        this.kdkControlModel.publishHints();
        this.fallbackTimer = Util.isClusterMapFPK(env.getFramework()) && Q7FPK_FALLBACK_TIMEOUT > 0
            ? new Timer("ClusterKDKHandler#fallbackTimer", Q7FPK_FALLBACK_TIMEOUT, true, new DefaultTimerListener() {
                public void fireTimer(Timer timer) {
                    synchronized (mutex) {
                        if (expectedKdkVisibilityInTheFuture != kdkVisible) {
                            logChannel.log(100000, "ClusterKDKHandler - did not get request from Kombi in time... setting expected KDK visibility: %1", expectedKdkVisibilityInTheFuture);
                            setKDKVisibility(expectedKdkVisibilityInTheFuture);
                        }
                    }
                }
            })
            : null;
        if (Util.isClusterMMI(env.getFramework()) && !new File(TT_OFF_MARKER).exists()) {
            TtKdk.setGuidanceListener(this);
            if (TtKdk.isGuidanceActive()) {
                this.onGuidanceChanged(true);
            }
        }
    }

    public void updateKOMOViewEnabled(boolean enabled) {
        this.logChannel.log(1000000, "ClusterKDKHandler#setKOMOViewEnabled( %1 )", enabled);
        synchronized (this.mutex) {
            this.komoViewEnabled = enabled;
            this.refreshState();
        }
    }

    public void updateKOMOViewVisible(boolean visible) {
        this.logChannel.log(1000000, "ClusterKDKHandler#setKOMOViewVisible( %1 )", visible);
        synchronized (this.mutex) {
            this.komoViewVisible = visible;
            this.refreshState();
        }
    }

    public void updateRgActive(boolean active) {
        if (this.logChannel.isDebug2()) {
            this.logChannel.log(100000000, "ClusterKDKHandler#updateRgActive( %1 )", active);
        }
        synchronized (this.mutex) {
            this.rgActive = active;
            this.refreshState();
        }
    }

    /** CarPlay route guidance started or ended (MMI-in-cluster cars only). */
    public void onGuidanceChanged(boolean active) {
        this.logChannel.log(1000000, "ClusterKDKHandler#onGuidanceChanged( CarPlay %1 )", active);
        synchronized (this.mutex) {
            this.carplayRg = active && TtKdk.tileAreaIfActive() != null;
            this.refreshState();
        }
    }

    private void refreshState() {
        this.refreshState(this.kdkVisible);
    }

    private void refreshState(boolean visible) {
        if (!Util.isClusterMMI(this.env.getFramework()) && !Util.isClusterMapFPK(this.env.getFramework())) {
            this.logChannel.log(100000000, "ClusterKDKHandler#refreshKDKVisibility() - not running on MMI-Cluster/FPK - ignore");
            return;
        }
        boolean enabled = this.komoViewEnabled || this.carplayRg;
        boolean komoVisible = this.komoViewVisible || this.carplayRg;
        boolean guiding = this.rgActive || this.carplayRg;
        Buffer buffer = new Buffer(100);
        buffer.append("komoViewEnabled: ").append(this.komoViewEnabled).append(", komoViewVisible: ").append(this.komoViewVisible).append(", rgActive: ").append(this.rgActive).append(", carplayRg: ").append(this.carplayRg).append(", isInStandBy: ").append(this.isInStandBy).append(", clamp15: ").append(this.clamp15);
        this.logChannel.log(1000000, "ClusterKDKHandler#refreshState() - %1", (Object) buffer);
        boolean available = enabled && komoVisible;
        this.expectedKdkVisibilityInTheFuture = available && !this.isInStandBy && guiding;
        if (Util.isClusterMapFPK(this.env.getFramework())) {
            this.expectedKdkVisibilityInTheFuture = this.expectedKdkVisibilityInTheFuture && this.clamp15;
        }
        if (Util.isClusterMMI(this.env.getFramework())) {
            visible = this.expectedKdkVisibilityInTheFuture;
        }
        buffer.clear();
        buffer.append("KDK available: ").append(this.kdkAvailable).append(" -> ").append(available);
        buffer.append(", KDK visible: ").append(this.kdkVisible).append(" -> ").append(visible);
        buffer.append(", expected KDK visibility: ").append(this.expectedKdkVisibilityInTheFuture);
        this.logChannel.log(1000000, "ClusterKDKHandler#refreshState() - %1", (Object) buffer);
        if (this.fallbackTimer != null) {
            if (this.expectedKdkVisibilityInTheFuture != visible) {
                this.fallbackTimer.restart();
            } else {
                this.fallbackTimer.cancel();
            }
        }
        if (available != this.kdkAvailable || visible != this.kdkVisible) {
            this.kdkAvailable = available;
            this.kdkVisible = visible;
            this.refreshHints();
            this.notifyKombi();
        }
    }

    private void notifyKombi() {
        if (Util.isClusterMMI(this.env.getFramework())) {
            this.logChannel.log(100000000, "ClusterKDKHandler#notifyKombi() - ignoring (is cluster MMI)");
            return;
        }
        this.combiBapListener.setSupplementaryMapVisibility(this.kdkVisible, true);
        if (this.kdkAvailable) {
            this.combiBapListener.setSupplementaryMapView(1);
        } else {
            this.combiBapListener.setSupplementaryMapView(0);
        }
    }

    public void setKDKVisibility(boolean visible) {
        if (!Util.isClusterMapFPK(this.env.getFramework())) {
            this.logChannel.log(10000000, "ClusterKDKHandler#setKDKVisibility() - not running on Q7-FPK version - ignore");
            return;
        }
        this.logChannel.log(1000000, "ClusterKDKHandler#setKDKVisibility() - visible: %1", visible);
        synchronized (this.mutex) {
            this.refreshState(visible);
        }
    }

    private void refreshHints() {
        this.setKDKVisibilityHints();
        this.setKDKPositionHints();
        this.kdkControlModel.publishHints();
    }

    private void setKDKVisibilityHints() {
        this.logChannel.log(1000000, "ClusterKDKHandler#setKDKVisibilityHints() - KDK available: %1, KDK visible: %2", this.kdkAvailable, this.kdkVisible);
        if (this.kdkVisible) {
            this.kdkControlModel.addHint(16);
        } else {
            this.kdkControlModel.removeHint(16);
        }
        if (this.kdkAvailable && Util.isClusterMapFPK(this.env.getFramework()) || this.kdkVisible) {
            this.kdkControlModel.addHint(4);
        } else {
            this.kdkControlModel.removeHint(4);
        }
    }

    private void setKDKPositionHints() {
        if (!Util.isClusterMapFPK(this.env.getFramework())) {
            this.logChannel.log(100000000, "ClusterKDKHandler#viewSizeChanged() - not running on Q7-FPK version - ignore");
            return;
        }
        if (this.viewSizeChangeHandler.isSmallStageActive()) {
            this.kdkControlModel.addHint(8);
            this.logChannel.log(1000000, "ClusterKDKHandler#setKDKPositionHints() - small stage - kdk in tube");
        } else {
            this.kdkControlModel.removeHint(8);
            this.logChannel.log(1000000, "ClusterKDKHandler#setKDKPositionHints() - big stage - kdk in flap");
        }
    }

    public void viewSizeChanged(int viewSize) {
        this.logChannel.log(1000000, "ClusterKDKHandler#viewSizeChanged() - newViewSize: %1", (long) viewSize);
        synchronized (this.mutex) {
            this.refreshHints();
        }
    }

    public void notifyPowerListenerOnEnterState(int state, int reason) {
        this.logChannel.log(1000000, "ClusterKDKHandler#notifyPowerListenerOnEnterState( %1 )", (long) state);
        if (state == 2) {
            synchronized (this.mutex) {
                if (!this.isInStandBy) {
                    this.isInStandBy = true;
                    this.refreshState();
                }
            }
        }
    }

    public void notifyPowerListenerOnExitState(int state, int reason) {
        this.logChannel.log(1000000, "ClusterKDKHandler#notifyPowerListenerOnExitState( %1 )", (long) state);
        if (state == 2) {
            synchronized (this.mutex) {
                if (this.isInStandBy) {
                    this.isInStandBy = false;
                    this.refreshState();
                }
            }
        }
    }

    public void notifyPowerTriggerAction(int state, int reason) {
    }

    public void updateClampState(boolean clamp30, boolean clamp15, boolean clampS, boolean clampX) {
        this.logChannel.log(1000000, "ClusterKDKHandler#updateClampState() - clamp15 = %1", clamp15);
        synchronized (this.mutex) {
            this.clamp15 = clamp15;
            this.refreshState();
        }
    }

    public void cleanup() {
        TtKdk.clearGuidanceListener(this);
        if (this.fallbackTimer != null) {
            this.fallbackTimer.cancel();
        }
    }
}
