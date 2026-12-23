#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.  QNX 6.5 /bin/sh is ksh.
# CarPlay uninstaller for the MHI2 TT.
#   - put the stock mm-ipod and btstack back;
#   - remove the files we added and own (jar, iAP2 capture, renderer, cursor, wireless, settings);
#   - switch back on the jars the install renamed to *.carplay-off.
# Idempotent: re-running is a no-op once everything is restored.
# Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
set -u
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
unset LD_PRELOAD

case $0 in */*) D=${0%/*} ;; *) D=. ;; esac
D=$(cd "$D" && pwd) || exit 1

# GEM runs on MMX. Forward a manual RCC launch (false once on MMX -> no loop).
if [ ! -d /mnt/app/eso/hmi/lsd ] && [ -d /net/mmx/mnt/app/eso/hmi/lsd ]; then
    exec on -f mmx /bin/sh "$D/custom.sh" ${1+"$@"}
fi

JARS=/mnt/app/eso/hmi/lsd/jars
JAR=carplay_hook_mhi2_tt.jar
# Keep in step with OFF_JARS in the installer.
OFF_JARS="carplay_hook.jar carplay_hook_cn.jar NavActiveIgnore.jar navignore_audi.jar navignore_vw.jar"
OFF=.carplay-off
SBIN=/mnt/app/armle/usr/sbin
HOOKS=/mnt/app/root/hooks
LIB=libcarplay_iap2_capture.so
BTSTACK=/mnt/app/eso/bin/apps/btstack
WIRELESS=$HOOKS/wireless
SWITCHES=/mnt/persist/carplay_tt

echo "custom.sh: CarPlay (MHI2 TT) uninstall"
echo "Remounting app read-write..."
mount -uw /mnt/app 2>/dev/null || { echo "FAILED remount app"; exit 1; }

if grep -q 'carplay-tt mm-ipod wrapper' "$SBIN/mm-ipod" 2>/dev/null; then
    [ -f "$SBIN/mm-ipod.orig" ] || { echo "FAILED: no $SBIN/mm-ipod.orig - left the wrapper in place"; exit 1; }
    mv -f "$SBIN/mm-ipod.orig" "$SBIN/mm-ipod" || { echo "FAILED restore $SBIN/mm-ipod"; exit 1; }
    echo "  restored the stock $SBIN/mm-ipod"
fi
rm -f "$HOOKS/$LIB" "$HOOKS"/iap2-*.cfg "$HOOKS/maneuver_render" "$HOOKS/flag_atlas.rgba" \
    "$HOOKS/touch_cursor" ||
    { echo "FAILED remove the native files"; exit 1; }
if grep -q 'carplay-tt btstack wrapper' "$BTSTACK" 2>/dev/null; then
    [ -s "$WIRELESS/stock/btstack" ] ||
        { echo "FAILED: no $WIRELESS/stock/btstack - left the wrapper in place"; exit 1; }
    mv -f "$WIRELESS/stock/btstack" "$BTSTACK" || { echo "FAILED restore $BTSTACK"; exit 1; }
    echo "  restored the stock $BTSTACK"
fi
rm -rf "$WIRELESS" "$WIRELESS.carplay-new" "$WIRELESS.carplay-old" ||
    { echo "FAILED remove $WIRELESS"; exit 1; }
rm -rf "$SWITCHES" || echo "  could not remove $SWITCHES"

if [ -e "$JARS/$JAR" ]; then
    rm -f "$JARS/$JAR" "$JARS/._$JAR" || { echo "FAILED remove $JARS/$JAR"; exit 1; }
    echo "  removed $JARS/$JAR"
else
    echo "  nothing to remove"
fi
for j in $OFF_JARS; do
    if [ -e "$JARS/$j$OFF" ] && [ ! -e "$JARS/$j" ]; then
        mv -f "$JARS/$j$OFF" "$JARS/$j" || { echo "FAILED switch on $JARS/$j"; exit 1; }
        echo "  switched $JARS/$j back on"
    fi
done
sync
echo "DONE (uninstall). Reboot the HU."
