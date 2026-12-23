/*
 * EarlyMode - keeps the iPhone's mode report until the HMI has started the service.
 *
 * The HMI opens the CarPlay screen on a mode report that comes after startService. On a cable
 * that is the usual order. A wireless phone keeps its session while the HMI restarts or drops
 * and picks it again, so its report is there first, and the HMI would note "CarPlay has the
 * screen" without ever switching to it. While on, a report that comes too early waits here and
 * is passed on after startService. Off by default.
 *
 * Java 1.4 / JCL Foundation 1.1 compatible.
 */
package com.luka.carplay.core;

import de.esolutions.fw.util.commons.job.DispatcherBase;

public final class EarlyMode {
    private static boolean on;
    private static boolean started;
    private static Runnable last;
    private static DispatcherBase dispatcher;

    private EarlyMode() {
    }

    /** On while the next CarPlay phone can only be a wireless one. */
    public static synchronized void set(boolean now) {
        on = now;
        if (!now) last = null;
    }

    /** The session ended; its report says nothing about the next one. */
    public static synchronized void sessionEnded() {
        last = null;
        started = false;
    }

    /** True: the report waits, and deliver runs on the dispatcher once the service started. */
    public static synchronized boolean hold(DispatcherBase d, Runnable deliver) {
        if (!on) return false;
        dispatcher = d;
        last = deliver;
        return !started;
    }

    /** The newest report again, even if the HMI had it before: it forgets it with the service. */
    public static synchronized void serviceStarted() {
        boolean again = !started;
        started = true;
        if (on && again && last != null) dispatcher.execute(last);
    }

    public static synchronized void serviceStopped() {
        started = false;
    }
}
