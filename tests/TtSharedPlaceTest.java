/*
 * TtSharedPlaceTest - a shared place on a TT without the eCall popup: it goes to Audi navigation, and the
 * "Shared place" row decides whether navigation opens or CarPlay stays.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
package com.luka.carplay.core;

import com.luka.carplay.connectivity.CarPlaySettingsUi;
import de.audi.app.terminalmode.IContext;
import de.audi.app.terminalmode.osgi.IServiceManager;
import de.audi.atip.base.IFrameworkAccess;
import de.audi.atip.hmi.HMIService;
import de.audi.atip.hmi.model.AbstractModelBank;
import de.audi.atip.hmi.model.ButtonListener;
import de.audi.atip.hmi.model.ButtonModel;
import de.audi.atip.interapp.NaviADBService;
import de.audi.atip.log.LogChannel;
import de.audi.atip.log.LogChannelFactory;
import java.lang.reflect.Constructor;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import org.osgi.framework.ServiceReference;

public final class TtSharedPlaceTest {
    static final int NAV_KEY = 116;

    static <T> T proxy(Class<T> c, InvocationHandler h) {
        return c.cast(Proxy.newProxyInstance(c.getClassLoader(), new Class<?>[] {c}, h));
    }

    static Object nothing(Method m) {
        Class<?> r = m.getReturnType();
        return r == boolean.class ? (Object) Boolean.FALSE : r == int.class ? (Object) Integer.valueOf(0) : null;
    }

    public static void main(String[] args) throws Exception {
        final LogChannel log = new LogChannel() {
            public void log(int a, String b, Object c, Object d, Object e, Object f, long g, long h, long i, int j, Throwable k) { }
            public void log(int a, int b, Object c, Object d, Object e, Object f, long g, long h, long i, int j, Throwable k) { }
        };
        AbstractModelBank.initLogging(proxy(LogChannelFactory.class, (o, m, a) -> log));
        final List<String> done = new ArrayList<String>();
        final NaviADBService navi = proxy(NaviADBService.class, (o, m, a) -> {
            done.add(m.getName());
            return nothing(m);
        });
        final ServiceReference ref = proxy(ServiceReference.class, (o, m, a) -> nothing(m));
        final IServiceManager services = proxy(IServiceManager.class, (o, m, a) ->
            m.getName().equals("getServiceReferences") ? new ServiceReference[] {ref}
                : m.getName().equals("getService") ? navi : nothing(m));
        final ButtonModel key = new ButtonModel(NAV_KEY);
        key.setButtonListener(proxy(ButtonListener.class, (o, m, a) -> {
            done.add("NAV " + m.getName());
            return nothing(m);
        }));
        final HMIService hmi = proxy(HMIService.class, (o, m, a) ->
            m.getName().equals("getModel") && a[0].equals(Integer.valueOf(NAV_KEY)) ? key : nothing(m));
        final IFrameworkAccess fw = proxy(IFrameworkAccess.class, (o, m, a) ->
            m.getName().equals("getHMIService") ? hmi : nothing(m));
        FrameworkRef framework = new FrameworkRef(proxy(IContext.class, (o, m, a) ->
            m.getName().equals("getFramework") ? fw : m.getName().equals("getServiceManager") ? services : nothing(m)));

        Class<?> type = Class.forName("com.luka.carplay.core.DestinationSharingModule$PendingDest");
        Constructor<?> create = type.getDeclaredConstructors()[0];
        create.setAccessible(true);
        Object place = create.newInstance("13.37", "52.50", "Potsdamer Platz", Integer.valueOf(1), Boolean.TRUE);
        Method hand = DestinationSharingModule.class.getDeclaredMethod("dispatchToNavi",
            FrameworkRef.class, type, boolean.class, int.class);
        hand.setAccessible(true);
        for (int stay = 0; stay < 2; stay++) {
            CarPlaySettingsUi.selectDestSharing(stay);
            done.clear();
            hand.invoke(null, framework, place, Boolean.FALSE, Integer.valueOf(CarPlaySettingsUi.DEST_SHARING_AUDI_NAV));
            String want = stay == 0 ? "[showDestinationInMap, NAV keyTyped]" : "[showDestinationInMap]";
            if (!done.toString().equals(want)) throw new AssertionError("stay " + stay + ": " + done);
        }
        System.out.println("TT shared place PASS");
    }
}
