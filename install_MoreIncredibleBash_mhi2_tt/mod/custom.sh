#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.
# QNX 6.5 /bin/sh is ksh (pdksh); this script stays inside its portable subset.
# Copy the contents of this mod/ onto the M.I.B. SD card; the jar lives in mod/carplay/.
#
# MHI2 (Tegra) TT install. Only the Java part exists for the TT so far, so this installs
# the one jar (carplay_hook_mhi2_tt.jar) onto the HMI bootclasspath and nothing else. The
# native hook, the maneuver renderer and the config edits that the MHI2Q installer makes do
# not apply until those are ported, so until then the cluster maneuver tile stays dormant
# (DisplayManagerMIB2High only arms it when /mnt/app/root/hooks/maneuver_render exists).
# Reversible: the jar is an added file with no stock to back up, so uninstall just removes it.
# Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
set -u
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
unset LD_PRELOAD

case $0 in */*) D=${0%/*} ;; *) D=. ;; esac
D=$(cd "$D" && pwd) || exit 1

# GEM runs on MMX. Forward a manual RCC launch (the MMX-local check below is false
# once we are on MMX, so this never loops).
if [ ! -d /mnt/app/eso/hmi/lsd ] && [ -d /net/mmx/mnt/app/eso/hmi/lsd ]; then
    exec on -f mmx /bin/sh "$D/custom.sh" "$@"
fi

RES=$D/carplay
ACTION=${1:-install}
JARS=/mnt/app/eso/hmi/lsd/jars
JAR=carplay_hook_mhi2_tt.jar
DEST=$JARS/$JAR

# lsd.sh puts every *.jar and *.zip under this dir (subdirs too) on j9's bootclasspath.
# The stock MU1339 files:
STOCK_JARS="AppDevelopment.jar DevelopmentStubEvo.jar RemoteHMI-Libs-Ext.jar diag.jar
    lang_data.zip locale.zip xEventRecorder.jar xEventRecorderEvo.jar xTcpKeyPanel.jar xTcpLog.jar"
# Jars that replace the same HMI classes: the MHI2Q variants of this project and M.I.B.'s
# NavActiveIgnore (it replaces org.dsi.ifc.carplay.AppState, which the cluster lifecycle
# relies on). Install renames them to *.carplay-off, which lsd.sh does not load; uninstall
# renames them back.
OFF_JARS="carplay_hook.jar carplay_hook_cn.jar NavActiveIgnore.jar navignore_audi.jar navignore_vw.jar"
OFF=.carplay-off

# RCC EEPROM reads go through modifyE2P, which prints "0x<addr> <hex>" lines and can block
# until the RCC E2P service is up, so each read runs with a 10 s limit.
e2p_bytes() {
    out=/tmp/carplay_e2p.$$
    $1 > "$out" 2>/dev/null &
    p=$!; i=0
    while kill -0 $p 2>/dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i+1)); done
    kill $p 2>/dev/null
    while read -r addr rest; do
        case $addr in 0x*|0X*) ;; *) continue ;; esac
        for tok in $rest; do
            while [ -n "$tok" ]; do
                b=${tok%"${tok#??}"}; tok=${tok#??}
                case $b in [0-9a-fA-F][0-9a-fA-F]) echo "$b" ;; *) break ;; esac
            done
        done
    done < "$out"
    rm -f "$out"
}

# Platform train from E2P, read like M.I.B. (modifyE2P r 3A0 19):
# platform _ region _ brand(AU=Audi)+generation _ version.
E2P_READ=${E2P_READ:-"on -f rcc /usr/apps/modifyE2P r 3A0 19"}
# If E2P gives nothing, fall back to the train the RCC caches for SWDL, as M.I.B. does.
CACHED_TRAIN=${CACHED_TRAIN:-/net/rcc/mnt/efs-persist/SWDL/CachedTrain.txt}
read_train() {
    TRAIN=
    TRAIN_SRC=E2P
    for b in $(e2p_bytes "$E2P_READ"); do
        d=$((16#$b))
        [ $d -ge 32 ] && [ $d -lt 127 ] || continue
        TRAIN=$TRAIN$(printf "\\$((d/64))$((d/8%8))$((d%8))")
    done
    if [ -z "$TRAIN" ] && [ -r "$CACHED_TRAIN" ]; then
        line=
        read -r line < "$CACHED_TRAIN"
        TRAIN=${line%%[!A-Za-z0-9_]*}
        TRAIN_SRC=$CACHED_TRAIN
    fi
}
train_field() {   # $1 = field number (1 platform, 2 region, 3 brand+gen, 4 version)
    t=$TRAIN; i=1
    while [ $i -lt "$1" ]; do case $t in *_*) t=${t#*_} ;; *) t= ;; esac; i=$((i+1)); done
    echo "${t%%_*}"
}

echo "custom.sh: CarPlay (MHI2 TT) $ACTION"

case $ACTION in
install)
    read_train
    if [ -z "$TRAIN" ]; then
        echo "FAILED: could not read the platform train (E2P, $CACHED_TRAIN) - nothing was changed"
        exit 1
    fi
    brand=$(train_field 3); gen=${brand#??}; brand=${brand%"$gen"}
    echo "  Train: $TRAIN from $TRAIN_SRC (platform $(train_field 1), region $(train_field 2), brand $brand, gen $gen)"
    # The jar replaces whole stock HMI classes of the Audi TT 8S (MHI2 AU43x, MU1339 line).
    # Only the supported platform may load these replacement HMI classes.
    if [ "$(train_field 1)" != MHI2 ] || [ "$brand" != AU ] || [ "$gen" != 43x ]; then
        echo "FAILED: this build is for the Audi TT 8S (MHI2 AU43x) only - nothing was changed"
        echo "        if your E2P train reads AU43x differently, check it and adjust the gate"
        exit 1
    fi
    [ -d "$JARS" ] || { echo "FAILED: no HMI jars dir at $JARS"; exit 1; }
    [ -f "$RES/$JAR" ] || { echo "FAILED: $JAR not on the card (copy mod/ again)"; exit 1; }

    # Another mod's jar may replace the same stock classes; two versions of one class can
    # keep the HMI from starting. Stop on anything unknown before changing anything.
    unknown=0
    list=/tmp/carplay_jars.$$
    find "$JARS" -name '*.jar' -or -name '*.zip' > "$list" 2>/dev/null
    while IFS= read -r path; do
        name=${path#"$JARS"/}
        known=0
        case $name in
        */*) ;;
        "$JAR"|"._$JAR") known=1 ;;
        *) for j in $STOCK_JARS $OFF_JARS; do [ "$name" = "$j" ] && known=1; done ;;
        esac
        if [ $known = 0 ]; then
            echo "  unknown: $path"
            unknown=1
        fi
    done < "$list"
    rm -f "$list"
    if [ $unknown = 1 ]; then
        if [ "${IGNORE_CONFLICTS:-0}" = 1 ] || [ -e "$RES/IGNORE_CONFLICTS" ]; then
            echo "  IGNORE_CONFLICTS set: installing next to the unknown jars"
        else
            echo "FAILED: unknown jars on the HMI classpath - nothing was changed"
            echo "        remove the other mod first, or put an empty IGNORE_CONFLICTS file"
            echo "        in mod/carplay/ if you know they are harmless"
            exit 1
        fi
    fi

    echo "Remounting app read-write..."
    mount -uw /mnt/app 2>/dev/null || { echo "FAILED remount app"; exit 1; }
    tmp=$DEST.carplay-new.$$
    cp "$RES/$JAR" "$tmp" || { echo "FAILED copy $tmp"; rm -f "$tmp"; exit 1; }
    chmod 644 "$tmp" || { echo "FAILED chmod $tmp"; rm -f "$tmp"; exit 1; }
    # On any failure from here on: drop the staged copy, switch the renamed jars back on.
    switched=
    undo() {
        rm -f "$tmp"
        for j in $switched; do mv -f "$JARS/$j$OFF" "$JARS/$j" && echo "  restored $JARS/$j"; done
    }
    trap undo EXIT
    trap 'exit 1' HUP INT TERM

    for j in $OFF_JARS; do
        if [ -e "$JARS/$j" ]; then
            mv -f "$JARS/$j" "$JARS/$j$OFF" || { echo "FAILED switch off $JARS/$j"; exit 1; }
            switched="$switched $j"
            echo "  switched off $JARS/$j (now $j$OFF)"
        fi
    done
    # AppleDouble junk from a Mac-written card would also land on the bootclasspath.
    rm -f "$JARS/._$JAR"

    mv -f "$tmp" "$DEST" || { echo "FAILED activate $DEST"; exit 1; }
    trap - EXIT HUP INT TERM
    echo "  $DEST"
    sync
    echo "DONE (install). Reboot the HU to load."
    echo "Note: the cluster maneuver tile stays off until the renderer is installed;"
    echo "      'touch /mnt/app/carplay_tt_nokdk' disables the tile layer entirely."
    ;;
uninstall)
    mount -uw /mnt/app 2>/dev/null || { echo "FAILED remount app"; exit 1; }
    rm -f "$DEST" "$JARS/._$JAR" || { echo "FAILED remove $DEST"; exit 1; }
    echo "  removed $DEST"
    for j in $OFF_JARS; do
        if [ -e "$JARS/$j$OFF" ] && [ ! -e "$JARS/$j" ]; then
            mv -f "$JARS/$j$OFF" "$JARS/$j" || { echo "FAILED switch on $JARS/$j"; exit 1; }
            echo "  switched $JARS/$j back on"
        fi
    done
    sync
    echo "DONE (uninstall). Reboot the HU."
    ;;
*)
    echo "usage: custom.sh [install|uninstall]"; exit 2
    ;;
esac
