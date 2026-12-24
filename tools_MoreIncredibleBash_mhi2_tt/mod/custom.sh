#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script: Audi TT tools, for a unit without a shell.
# QNX 6.5 /bin/sh is ksh (pdksh); this script stays inside its portable subset.
#
# Each run:
#   1. switches the marker files listed in mod/markers.txt (+name / -name);
#   2. saves the unit's state, its configs, what the displaymanager reports (with a
#      screenshot of the cluster) and the CarPlay logs to <card>/tt_logs/NNN/;
#   3. prints a short summary on screen.
# Numbered folders, because the unit's clock is often wrong. Nothing else is changed.
# Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
set -u
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/sbin
export PATH
unset LD_PRELOAD

case $0 in */*) D=${0%/*} ;; *) D=. ;; esac
D=$(cd "$D" && pwd) || exit 1

# The logs live in the MMX's /tmp. Forward a manual RCC launch.
if [ ! -d /mnt/app/eso/hmi/lsd ] && [ -d /net/mmx/mnt/app/eso/hmi/lsd ]; then
    exec on -f mmx /bin/sh "$D/custom.sh" ${1+"$@"}
fi

# ---- Paths -------------------------------------------------------------------
APP=/mnt/app
SRC=/tmp
SBIN=$APP/armle/usr/sbin
HOOKS=$APP/root/hooks
ETC=/mnt/system/etc
DMDT=$APP/eso/bin/apps/dmdt
CARD=${CARPLAY_CARD:-${D%/mod}}
KNOWN="carplay_verbose carplay_tt_rgi carplay_tt_norgi carplay_tt_nocapture carplay_tt_norender carplay_tt_nokdk carplay_tt_keys carplay_tt_dest carplay_tt_vehicle carplay_tt_diesel carplay_tt_cursor carplay_tt_cover carplay_tt_calls carplay_tt_siri carplay_tt_wireless"
# These have a row on the CarPlay settings page, which keeps them in persistent storage.
SWITCHES=/mnt/persist/carplay_tt
marker() {
    case $1 in
    carplay_tt_rgi|carplay_tt_dest|carplay_tt_vehicle|carplay_tt_diesel|carplay_tt_keys|carplay_tt_cursor|carplay_tt_cover|carplay_tt_calls|carplay_tt_siri|carplay_tt_wireless) echo "$SWITCHES/$1" ;;
    *) echo "$APP/$1" ;;
    esac
}
echo "custom.sh: CarPlay (MHI2 TT) tools"

# ---- 1. Markers --------------------------------------------------------------
if [ -r "$D/markers.txt" ]; then
    remounted=0
    while read -r line; do
        case $line in '#'*|'') continue ;; esac
        op=${line%"${line#?}"}; name=${line#?}
        known=0
        for k in $KNOWN; do [ "$name" = "$k" ] && known=1; done
        if [ $known = 0 ] || { [ "$op" != + ] && [ "$op" != - ]; }; then
            echo "  skipped unknown line: $line"
            continue
        fi
        [ $remounted = 1 ] || { mount -uw $APP 2>/dev/null; remounted=1; mkdir -p "$SWITCHES"; }
        file=$(marker "$name")
        if [ "$op" = + ]; then
            : > "$file" && echo "  marker on:  $name" || echo "  FAILED marker on: $name"
        else
            rm -f "$file" && echo "  marker off: $name" || echo "  FAILED marker off: $name"
        fi
    done < "$D/markers.txt"
    sync
fi

# ---- 2. Save to the card -----------------------------------------------------
# It may be mounted read-only: remount the mount point.
can_write() { : > "$1/.carplay_write_test" 2>/dev/null && rm -f "$1/.carplay_write_test"; }
if ! can_write "$CARD"; then
    for m in "$CARD" /fs/sda0 /fs/sdb0 /fs/usb0_0 /net/mmx/fs/sda0 /net/mmx/fs/sdb0; do
        [ -d "$m/mod" ] || continue
        mount -uw "$m" 2>/dev/null
        can_write "$m" && { CARD=$m; break; }
    done
fi
OUT=
if can_write "$CARD"; then
    BASE=$CARD/tt_logs
    mkdir -p "$BASE"
    last=0
    for d in "$BASE"/*; do
        v=${d##*/}
        case $v in ''|*[!0-9]*) continue ;; esac
        while :; do case $v in 0?*) v=${v#0} ;; *) break ;; esac; done   # 008 is octal to ksh
        [ "$v" -gt "$last" ] && last=$v
    done
    n=$((last+1))
    case $n in ?) NN=00$n ;; ??) NN=0$n ;; *) NN=$n ;; esac
    OUT=$BASE/$NN
    mkdir -p "$OUT/tmp"
    run() { f=$OUT/$1; shift; "$@" > "$f" 2>&1 || echo "(exit $?)" >> "$f"; }
    echo "date $(date 2>&1)" > "$OUT/info.txt"
    run train.txt cat /net/rcc/mnt/efs-persist/SWDL/CachedTrain.txt
    run e2p_train.txt on -f rcc /usr/apps/modifyE2P r 3A0 19
    run files.txt ls -la "$SBIN" "$HOOKS" "$HOOKS/wireless" "$APP/eso/bin/apps/btstack" "$APP/eso/hmi/lsd/jars" "$APP" "$SWITCHES"
    run pidin_ar.txt pidin ar
    run sloginfo.txt sloginfo
    run dev_ipod.txt ls -l /dev/ipod*
    # displaymanager: clients (window captions), contexts, system info; read-only.
    # dmdt needs libdmdt_core.so from eso/lib and the production config dir; without the
    # config dir it aborts and leaves a core dump.
    dmdt() (
        LD_LIBRARY_PATH=$APP/eso/lib:/eso/lib:$APP/armle/lib:$APP/armle/usr/lib
        IPL_CONFIG_DIR=/etc/eso/production
        export LD_LIBRARY_PATH IPL_CONFIG_DIR
        exec "$DMDT" "$@"
    )
    run dmdt_gd.txt dmdt gd
    run dmdt_gc.txt dmdt gc
    run dmdt_gs.txt dmdt gs
    run dmdt_ts.txt dmdt ts 0 "$OUT/screen0"
    mkdir -p "$OUT/config"
    for f in "$ETC"/mm/iap2*.cfg "$ETC"/usblauncher_otg.lua "$ETC"/eso/production/*.json \
             "$HOOKS"/iap2-*.cfg; do
        [ -f "$f" ] && cp "$f" "$OUT/config/" 2>/dev/null
    done
    for f in "$SRC"/carplay_* "$SRC"/maneuver_render.log* "$SRC"/touch_cursor.log* "$SRC"/iap2.log*; do
        [ -f "$f" ] && cp "$f" "$OUT/tmp/" 2>/dev/null
    done
    sync
else
    echo "  card not writable: summary only"
fi

# ---- 3. Summary --------------------------------------------------------------
state() { [ -e "$1" ] && echo yes || echo no; }
if grep -q 'carplay-tt mm-ipod wrapper' "$SBIN/mm-ipod" 2>/dev/null; then ipod=wrapper
elif [ -e "$SBIN/mm-ipod" ]; then ipod=stock; else ipod=missing; fi
on=
for k in $KNOWN; do [ -e "$(marker "$k")" ] && on="$on $k"; done
echo "  jar:       $(state "$APP/eso/hmi/lsd/jars/carplay_hook_mhi2_tt.jar")"
echo "  mm-ipod:   $ipod (mm-ipod.orig: $(state "$SBIN/mm-ipod.orig"))"
echo "  capture:   $(state "$HOOKS/libcarplay_iap2_capture.so")  renderer: $(state "$HOOKS/maneuver_render")  cursor: $(state "$HOOKS/touch_cursor")"
if grep -q 'carplay-tt btstack wrapper' "$APP/eso/bin/apps/btstack" 2>/dev/null; then bt=wrapper; else bt=stock; fi
echo "  btstack:   $bt"
echo "  markers:  ${on:- none}"
pidin ar 2>/dev/null > "$SRC/carplay_tt_pidin.$$"
echo "  running:   mm-ipod: $(grep -c 'mm-ipod' "$SRC/carplay_tt_pidin.$$")  renderer: $(grep -c 'maneuver_render' "$SRC/carplay_tt_pidin.$$")  cursor: $(grep -c 'touch_cursor' "$SRC/carplay_tt_pidin.$$")"
grep 'mm-ipod' "$SRC/carplay_tt_pidin.$$" | sed -n 's/.*config=\([^,]*\).*/  config:    \1/p' | sed -n 1p
rm -f "$SRC/carplay_tt_pidin.$$"
nodes=$(echo /dev/ipod*)
[ "$nodes" = '/dev/ipod*' ] && nodes='none (no phone plugged in?)'
echo "  ipod node: $nodes"
# Last matching line of each log. QNX grep has no alternation (one pattern per call),
# and tail is not on every PATH.
show() { l=$(grep "$2" "$1" 2>/dev/null | sed -n '$p'); [ -n "$l" ] && echo "  > $l"; }
show "$SRC/carplay_java.log" 'TtKdkTile'
show "$SRC/carplay_mm_ipod.log" 'capture installed'
show "$SRC/carplay_mm_ipod.log" 'Unsupported iAP2 driver'
show "$SRC/carplay_mm_ipod.log" 'Identify prepared'
show "$SRC/carplay_mm_ipod.log" 'RGI send'
show "$SRC/maneuver_render.log" 'realized'
show "$SRC/maneuver_render.log" 'FAIL'
show "$SRC/maneuver_render.log" 'platform_kd: OK'
show "$SRC/touch_cursor.log" 'FAIL'
show "$SRC/touch_cursor.log" 'touch_cursor: ready'
show "$SRC/carplay_java.log" 'CursorPad'
show "$SRC/carplay_wireless.log" '[a-z]'
[ -n "$OUT" ] && echo "DONE: saved to $OUT" || echo "DONE (nothing saved)"
