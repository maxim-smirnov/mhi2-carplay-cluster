#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.  QNX 6.5 /bin/sh is ksh.
# CarPlay uninstaller for the MHI2 TT.
#   - put the stock mm-ipod, btstack and dio_manager back, and the firewall rules;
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
APPS=/mnt/app/eso/bin/apps
PF_FILES="/mnt/system/etc/pf.conf /mnt/system/etc/pf.ecm0.conf /mnt/system/etc/pf.mlan0.conf /mnt/system/etc/pf.ppp0.conf"
WIRELESS=$HOOKS/wireless
SWITCHES=/mnt/persist/carplay_tt
PAIRING=/mnt/persist/carplay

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
ours() { grep -q "carplay-tt $1 wrapper" "$APPS/$1" 2>/dev/null; }
for f in dio_manager btstack; do
    ours $f && [ ! -s "$WIRELESS/stock/$f" ] &&
        { echo "FAILED: no $WIRELESS/stock/$f - left the wrapper in place"; exit 1; }
done
for f in dio_manager btstack; do
    ours $f || continue
    mv -f "$WIRELESS/stock/$f" "$APPS/$f" || { echo "FAILED restore $APPS/$f"; exit 1; }
    echo "  restored the stock $APPS/$f"
done
rm -rf "$WIRELESS" "$WIRELESS.carplay-new" "$WIRELESS.carplay-old" "$HOOKS/airplay210.profile" ||
    { echo "FAILED remove $WIRELESS"; exit 1; }
for f in $PF_FILES; do
    # M.I.B.'s SSH installer keeps its own copy of the file, perhaps with our lines.
    for f in "$f" "$f.bu"; do
        grep -q 'carplay-tt$' "$f" 2>/dev/null || continue
        mount -uw /mnt/system 2>/dev/null
        cp -p "$f" "$f.carplay-new" && sed '/carplay-tt$/d' "$f" > "$f.carplay-new" && [ -s "$f.carplay-new" ] &&
            mv -f "$f.carplay-new" "$f" || { rm -f "$f.carplay-new"; echo "FAILED restore $f"; exit 1; }
        echo "  restored $f"
    done
done
rm -rf "$SWITCHES" "$PAIRING" || echo "  could not remove $SWITCHES"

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
