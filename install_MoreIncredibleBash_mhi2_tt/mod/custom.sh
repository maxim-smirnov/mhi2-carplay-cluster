#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.
# QNX 6.5 /bin/sh is ksh (pdksh); this script stays inside its portable subset.
# Copy the contents of this mod/ onto the M.I.B. SD card; the jar lives in mod/carplay/.
#
# MHI2 (Tegra) TT install. Installs carplay_hook_mhi2_tt.jar onto the HMI bootclasspath and
# the native parts that are on the card next to it:
#   libcarplay_iap2_capture.so  the iAP2 capture, plus a route-guidance copy of iap2.cfg
#   maneuver_render             the renderer in the cluster maneuver tile (+ flag_atlas.rgba);
#                               DisplayManagerMIB2High arms the tile when it is installed
#   touch_cursor                the touchpad cursor's window
#   wireless-daemon             wireless CarPlay, with libcarplay_receiver.so: also patches a copy of
#                               the unit's btstack, puts wrappers in place of btstack and
#                               dio_manager and opens the hotspot's firewall for CarPlay
# Any of the first three puts a wrapper in place of mm-ipod (stock binary kept as mm-ipod.orig): it loads
# the capture and starts the window programs. A part not on the card is removed from the unit.
# Reversible: uninstall removes what was added and puts the stock files back.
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
    exec on -f mmx /bin/sh "$D/custom.sh" ${1+"$@"}
fi

# ---- Paths -------------------------------------------------------------------
RES=$D/carplay
ACTION=${1:-install}
JARS=/mnt/app/eso/hmi/lsd/jars
JAR=carplay_hook_mhi2_tt.jar
DEST=$JARS/$JAR

# lsd.sh puts every *.jar and *.zip under this dir (subdirs too) on j9's bootclasspath.
# The stock MU1339 files:
STOCK_JARS="AppDevelopment.jar DevelopmentStubEvo.jar RemoteHMI-Libs-Ext.jar diag.jar
    lang_data.zip locale.zip xEventRecorder.jar xEventRecorderEvo.jar xTcpKeyPanel.jar xTcpLog.jar
    backup_AppDevelopment.jar"      # the stock one, when M.I.B. updated the engineering menu
# Jars that replace the same HMI classes: the MHI2Q variants of this project and M.I.B.'s
# NavActiveIgnore (it replaces org.dsi.ifc.carplay.AppState, which the cluster lifecycle
# relies on). Install renames them to *.carplay-off, which lsd.sh does not load; uninstall
# renames them back.
OFF_JARS="carplay_hook.jar carplay_hook_cn.jar NavActiveIgnore.jar navignore_audi.jar navignore_vw.jar"
OFF=.carplay-off

# iAP2 capture (optional). usblauncher starts mm-ipod by name from this dir on every plug.
SBIN=/mnt/app/armle/usr/sbin
HOOKS=/mnt/app/root/hooks
LIB=libcarplay_iap2_capture.so
RENDERER=maneuver_render
ATLAS=flag_atlas.rgba
CURSOR=touch_cursor
# Wireless CarPlay (optional). connectivity_launcher starts btstack, the Smartphone Integrator
# starts dio_manager, the CarPlay receiver.
BTSTACK=/mnt/app/eso/bin/apps/btstack
DIO=/mnt/app/eso/bin/apps/dio_manager
AIRPLAY=/mnt/app/eso/lib/libairplay.so
WIRELESS=$HOOKS/wireless
WIRELESS_FILES="wireless-daemon wireless_autoconf btstack_graft.bin btstack_graft.json btstack_patcher.py
    libcarplay_receiver.so wireless_install.py"
PROFILE=airplay210.profile
# The switches of the CarPlay settings page; an install keeps them.
SWITCHES=/mnt/persist/carplay_tt
# The receiver keeps the pairing with each iPhone here; the stock software has no such folder.
PAIRING=/mnt/persist/carplay
# The unit loads one of these, depending on how it is online.
PF_FILES="/mnt/system/etc/pf.conf /mnt/system/etc/pf.ecm0.conf /mnt/system/etc/pf.mlan0.conf /mnt/system/etc/pf.ppp0.conf"
STOCK_IAP2=${STOCK_IAP2:-/etc/mm/iap2.cfg}

# ---- Native parts ------------------------------------------------------------
is_elf() {
    [ "$(dd if="$1" bs=1 skip=1 count=3 2>/dev/null)" = ELF ]
}
is_wrapper() {
    grep -q 'carplay-tt mm-ipod wrapper' "$1" 2>/dev/null
}

# Before any change: sets IPOD_STATE to stock or ours, or fails.
native_check() {
    [ -r "$D/mm-ipod-wrapper.sh" ] || { echo "FAILED: mm-ipod-wrapper.sh not on the card (copy mod/ again)"; return 1; }
    if is_wrapper "$SBIN/mm-ipod"; then
        [ -f "$SBIN/mm-ipod.orig" ] || {
            echo "FAILED: the mm-ipod wrapper is in place but $SBIN/mm-ipod.orig is missing - nothing was changed"
            return 1; }
        IPOD_STATE=ours
    elif is_elf "$SBIN/mm-ipod"; then
        [ ! -e "$SBIN/mm-ipod.orig" ] || {
            echo "FAILED: $SBIN/mm-ipod.orig already exists (another mod?) - nothing was changed"
            return 1; }
        IPOD_STATE=stock
    else
        echo "FAILED: $SBIN/mm-ipod is neither the stock binary nor this card's wrapper"
        echo "        (another mod?) - nothing was changed"
        return 1
    fi
}

# install_file <name> <mode>: card copy -> $HOOKS, staged then moved into place.
install_file() {
    t=$HOOKS/$1.carplay-new.$$
    if ! { cp "$RES/$1" "$t" && chmod "$2" "$t" && mv -f "$t" "$HOOKS/$1"; }; then
        rm -f "$t"; echo "FAILED install $HOOKS/$1"; return 1
    fi
    echo "  $HOOKS/$1"
}

IAP2_CFGS=
for n in rgi dest vehicle rgi-dest rgi-vehicle dest-vehicle rgi-dest-vehicle; do
    IAP2_CFGS="$IAP2_CFGS $HOOKS/iap2-$n.cfg"
done

# stock_cfg [speed]: the stock config; with "speed" the [location] sentence list also has
# PASCD, so the driver offers wheel speed to the phone.
stock_cfg() {
    [ "$1" = speed ] || { cat "$STOCK_IAP2"; return; }
    sec=
    while IFS= read -r l || [ -n "$l" ]; do
        case $l in
            \[*) sec=$l ;;
            types=*PASCD*) ;;
            types=*) case $sec in \[location\]*) l=$l,PASCD ;; esac ;;
        esac
        print -r -- "$l"
    done < "$STOCK_IAP2"
}

# install_cfg <name> <messages from the phone> <messages to the phone> [speed]: the stock config
# with the extra message IDs. The wrapper picks one by the settings switches.
install_cfg() {
    t=$HOOKS/$1.carplay-new.$$
    # The unit has no printf (no ksh builtin, no binary); ksh's print takes the same escapes.
    if ! { { stock_cfg "${4:-}" &&
             print -n "\\n[ident]\\nrecvmsgs=$2\\nsendmsgs=$3\\n"; } > "$t" &&
           mv -f "$t" "$HOOKS/$1"; }; then
        rm -f "$t"; echo "FAILED write $HOOKS/$1"; return 1
    fi
    echo "  $HOOKS/$1"
}

install_capture() {
    install_file "$LIB" 755 || return 1
    if grep -qi '^ *\[ident\]' "$STOCK_IAP2" 2>/dev/null; then
        rm -f $IAP2_CFGS
        echo "  note: $STOCK_IAP2 already has an [ident] section; route guidance, destinations and vehicle data stay off"
    elif [ -r "$STOCK_IAP2" ]; then
        # From the phone, then to the phone.
        R1=0x5201,0x5202,0x5204; R2=0x5200,0x5203; D1=0x10DB; D2=0x10DA,0x10DC,0x10DD
        V1=0xA100,0xA102; V2=0xA101
        install_cfg iap2-rgi.cfg "$R1" "$R2" &&
        install_cfg iap2-dest.cfg "$D1" "$D2" &&
        install_cfg iap2-rgi-dest.cfg "$R1,$D1" "$R2,$D2" &&
        install_cfg iap2-vehicle.cfg "$V1" "$V2" speed &&
        install_cfg iap2-rgi-vehicle.cfg "$R1,$V1" "$R2,$V2" speed &&
        install_cfg iap2-dest-vehicle.cfg "$D1,$V1" "$D2,$V2" speed &&
        install_cfg iap2-rgi-dest-vehicle.cfg "$R1,$D1,$V1" "$R2,$D2,$V2" speed || return 1
    else
        echo "  note: no $STOCK_IAP2; route guidance, destinations and vehicle data stay off"
    fi
}

native_install() {
    mkdir -p "$HOOKS" || { echo "FAILED create $HOOKS"; return 1; }
    if [ $HAVE_RENDERER = 1 ]; then
        install_file "$RENDERER" 755 || return 1
        if [ -f "$RES/$ATLAS" ]; then install_file "$ATLAS" 644 || return 1
        else rm -f "$HOOKS/$ATLAS"; fi
    else
        rm -f "$HOOKS/$RENDERER" "$HOOKS/$ATLAS" || { echo "FAILED remove the renderer"; return 1; }
    fi
    if [ $HAVE_CURSOR = 1 ]; then
        install_file "$CURSOR" 755 || return 1
    else
        rm -f "$HOOKS/$CURSOR" || { echo "FAILED remove the touchpad cursor"; return 1; }
    fi
    if [ $HAVE_LIB = 1 ]; then
        install_capture || return 1
    else
        rm -f "$HOOKS/$LIB" $IAP2_CFGS || { echo "FAILED remove the capture files"; return 1; }
    fi
    if [ "$IPOD_STATE" = stock ]; then
        t=$SBIN/mm-ipod.orig.carplay-new.$$
        if ! { cp -p "$SBIN/mm-ipod" "$t" && mv -f "$t" "$SBIN/mm-ipod.orig" && sync; }; then
            rm -f "$t"; echo "FAILED keep the stock mm-ipod as mm-ipod.orig"; return 1
        fi
    fi
    t=$SBIN/mm-ipod.carplay-new.$$
    if ! { cp "$D/mm-ipod-wrapper.sh" "$t" && chmod 755 "$t" && mv -f "$t" "$SBIN/mm-ipod"; }; then
        rm -f "$t"
        [ "$IPOD_STATE" = stock ] && rm -f "$SBIN/mm-ipod.orig"
        echo "FAILED install the mm-ipod wrapper (is a phone plugged in? unplug it and run again)"
        return 1
    fi
    echo "  $SBIN/mm-ipod (wrapper; the stock binary is mm-ipod.orig)"
}

native_uninstall() {
    if is_wrapper "$SBIN/mm-ipod"; then
        [ -f "$SBIN/mm-ipod.orig" ] || { echo "FAILED: no $SBIN/mm-ipod.orig - left the wrapper in place"; return 1; }
        mv -f "$SBIN/mm-ipod.orig" "$SBIN/mm-ipod" || { echo "FAILED restore $SBIN/mm-ipod"; return 1; }
        echo "  restored the stock $SBIN/mm-ipod"
    fi
    rm -f "$HOOKS/$LIB" $IAP2_CFGS "$HOOKS/$RENDERER" "$HOOKS/$ATLAS" "$HOOKS/$CURSOR" ||
        { echo "FAILED remove the native files"; return 1; }
}

# ---- Wireless CarPlay --------------------------------------------------------
is_our_wrapper() {
    grep -q "carplay-tt ${1##*/} wrapper" "$1" 2>/dev/null
}

# Sets src to the stock binary behind $1: the file itself, or the copy its wrapper starts.
# 1: neither, another mod owns it. 2: our wrapper without its stock binary.
find_stock() {
    src=$1
    if is_our_wrapper "$1"; then
        src=$WIRELESS/stock/${1##*/}
        is_elf "$src" || { echo "FAILED: the ${1##*/} wrapper is in place but $src is missing"; return 2; }
    fi
    is_elf "$src" || { echo "  note: $1 is not the stock binary (another mod?); wireless CarPlay left out"; return 1; }
}

# The patcher runs in M.I.B.'s MicroPython.
find_mp() {
    mp=${CARPLAY_MICROPYTHON:-}
    [ -n "$mp" ] && return 0
    for c in "$D/../apps/sbin/beta/micropython" /fs/sda0/apps/sbin/beta/micropython \
             /fs/sdb0/apps/sbin/beta/micropython; do
        [ -f "$c" ] && { mp=$c; return 0; }
    done
    return 1
}

# M.I.B.'s SSH installer keeps a copy of each rule file and puts it back when SSH goes: without
# our lines, please.
strip_ssh_copy() {
    grep -q 'carplay-tt$' "$1.bu" 2>/dev/null || return 0
    cp -p "$1.bu" "$1.bu.new" && sed '/carplay-tt$/d' "$1.bu" > "$1.bu.new" && [ -s "$1.bu.new" ] &&
        mv -f "$1.bu.new" "$1.bu" || rm -f "$1.bu.new"
}

# edit_firewall add|remove: the CarPlay lines in the unit's rule files, each marked carplay-tt.
edit_firewall() {
    for f in $PF_FILES; do
        [ -f "$f" ] || continue
        t=$f.carplay-new
        cp -p "$f" "$t" || { rm -f "$t"; echo "FAILED copy $f"; return 1; }    # keeps the mode
        if [ $1 = add ]; then
            sed -f "$D/wireless-firewall.sed" "$f" > "$t" && grep -q 'carplay-tt$' "$t"
        else
            strip_ssh_copy "$f"
            grep -q 'carplay-tt$' "$f" || { rm -f "$t"; continue; }
            sed '/carplay-tt$/d' "$f" > "$t" && [ -s "$t" ]
        fi && mv -f "$t" "$f" || { rm -f "$t"; echo "FAILED edit $f"; return 1; }
        echo "  $f ($1 the CarPlay ports)"
    done
}

# Everything is staged first; the last step puts the wrappers in place of btstack and
# dio_manager. A unit this does not fit keeps both as they are.
wireless_install() {
    for f in $WIRELESS_FILES; do
        [ -f "$RES/$f" ] || { echo "FAILED: $f not on the card (copy mod/ again)"; return 1; }
    done
    for f in btstack-wrapper.sh dio-wrapper.sh wireless-start.sh wireless-firewall.sed; do
        [ -r "$D/$f" ] || { echo "FAILED: $f not on the card (copy mod/ again)"; return 1; }
    done
    find_stock "$DIO" || { [ $? = 1 ]; return; }
    dio=$src
    find_stock "$BTSTACK" || { [ $? = 1 ]; return; }
    find_mp || {
        echo "  note: no M.I.B. micropython on the card; wireless CarPlay left out"
        wireless_uninstall; return; }
    "$mp" -X heapsize=32M "$RES/btstack_patcher.py" check "$RES" "$src" > /dev/null || {
        echo "  note: this btstack is not supported; wireless CarPlay left out"
        wireless_uninstall; return; }
    # Without the firewall lines no phone gets through, so this comes before any change.
    mount -uw /mnt/system 2>/dev/null ||
        { echo "FAILED remount system (Bluetooth and CarPlay are unchanged)"; return 1; }
    # Where the receiver library finds its functions in this unit's libairplay.so.
    new=$WIRELESS.carplay-new
    rm -rf "$new"
    mkdir -p "$new/stock" || { echo "FAILED create $new"; return 1; }
    "$mp" -X heapsize=32M "$RES/wireless_install.py" check-airplay "$AIRPLAY" "$new/$PROFILE" > /dev/null || {
        echo "  note: this CarPlay receiver is not supported; wireless CarPlay left out"
        wireless_uninstall; return; }

    if ! { cp -p "$src" "$new/stock/btstack" && cp -p "$dio" "$new/stock/dio_manager" &&
           "$mp" -X heapsize=32M "$RES/btstack_patcher.py" patch "$RES" "$src" "$new/btstack" > /dev/null &&
           cp "$RES/wireless-daemon" "$RES/wireless_autoconf" "$RES/libcarplay_receiver.so" \
              "$D/wireless-start.sh" "$new/" &&
           chmod 755 "$new"/[!s]* "$new/wireless-start.sh" && mv -f "$new/$PROFILE" "$HOOKS/" &&
           cp "$D/btstack-wrapper.sh" "$BTSTACK.carplay-new" && chmod 755 "$BTSTACK.carplay-new" &&
           cp "$D/dio-wrapper.sh" "$DIO.carplay-new" && chmod 755 "$DIO.carplay-new"; }; then
        rm -rf "$new" "$BTSTACK.carplay-new" "$DIO.carplay-new"
        echo "FAILED prepare $WIRELESS (Bluetooth and CarPlay are unchanged)"; return 1
    fi
    # Never without programs that start: the old directory goes only after the new one is in place.
    old=$WIRELESS.carplay-old
    rm -rf "$old"
    [ ! -d "$WIRELESS" ] || mv "$WIRELESS" "$old" ||
        { rm -rf "$new" "$BTSTACK.carplay-new" "$DIO.carplay-new"; echo "FAILED replace $WIRELESS"; return 1; }
    if ! { mv "$new" "$WIRELESS" && sync && mv -f "$BTSTACK.carplay-new" "$BTSTACK"; }; then
        rm -rf "$new" "$BTSTACK.carplay-new" "$DIO.carplay-new"
        [ ! -d "$old" ] || { rm -rf "$WIRELESS"; mv "$old" "$WIRELESS"; }
        echo "FAILED install the btstack wrapper"; return 1
    fi
    rm -rf "$old"
    mv -f "$DIO.carplay-new" "$DIO" ||
        { rm -f "$DIO.carplay-new"; echo "FAILED install the dio_manager wrapper"; return 1; }
    echo "  $WIRELESS"
    echo "  $BTSTACK, $DIO (wrappers; the stock binaries are in wireless/stock)"
    edit_firewall add
}

wireless_uninstall() {
    for f in "$DIO" "$BTSTACK"; do
        is_our_wrapper "$f" || continue
        is_elf "$WIRELESS/stock/${f##*/}" ||
            { echo "FAILED: no $WIRELESS/stock/${f##*/} - left the wrapper in place"; return 1; }
    done
    for f in "$DIO" "$BTSTACK"; do
        is_our_wrapper "$f" || continue
        mv -f "$WIRELESS/stock/${f##*/}" "$f" || { echo "FAILED restore $f"; return 1; }
        echo "  restored the stock $f"
    done
    rm -rf "$WIRELESS" "$WIRELESS.carplay-new" "$WIRELESS.carplay-old" "$HOOKS/$PROFILE" ||
        { echo "FAILED remove $WIRELESS"; return 1; }
    grep -q 'carplay-tt$' $PF_FILES 2>/dev/null || return 0
    mount -uw /mnt/system 2>/dev/null || { echo "FAILED remount system"; return 1; }
    edit_firewall remove
}

# ---- Platform train ----------------------------------------------------------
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
        # print, not printf (none on the unit); print wants octal as \0nnn.
        TRAIN=$TRAIN$(print -n "\\0$((d/64))$((d/8%8))$((d%8))")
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

# ---- Run ---------------------------------------------------------------------
echo "custom.sh: CarPlay (MHI2 TT) $ACTION"
[ -r "$RES/VERSION" ] && echo "  Version: $(cat "$RES/VERSION")"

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
    HAVE_LIB=0; [ -f "$RES/$LIB" ] && HAVE_LIB=1
    HAVE_RENDERER=0; [ -f "$RES/$RENDERER" ] && HAVE_RENDERER=1
    HAVE_CURSOR=0; [ -f "$RES/$CURSOR" ] && HAVE_CURSOR=1
    NATIVE=0
    if [ $HAVE_LIB$HAVE_RENDERER$HAVE_CURSOR != 000 ]; then
        native_check || exit 1
        NATIVE=1
    fi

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
    if [ $NATIVE = 1 ]; then
        native_install || { sync; echo "FAILED: the jar is installed, the native parts are not"; exit 1; }
    else
        echo "  no $LIB, $RENDERER or $CURSOR on the card: native parts not installed"
        native_uninstall || { sync; echo "FAILED: the jar is installed, the old native parts remain"; exit 1; }
    fi
    if [ -f "$RES/wireless-daemon" ]; then
        wireless_install || { sync; echo "FAILED: everything but wireless CarPlay is installed"; exit 1; }
    else
        wireless_uninstall || { sync; echo "FAILED: the old wireless parts remain"; exit 1; }
    fi
    sync
    echo "DONE (install). Reboot the HU to load."
    [ $HAVE_RENDERER = 1 ] || echo "Note: the cluster maneuver tile stays off until the renderer is installed."
    echo "      Switches: Connection manager, Options, CarPlay settings (all off at first)."
    echo "      'touch /mnt/app/carplay_tt_nokdk' disables the tile layer entirely."
    ;;
uninstall)
    mount -uw /mnt/app 2>/dev/null || { echo "FAILED remount app"; exit 1; }
    native_uninstall || exit 1
    wireless_uninstall || exit 1
    rm -f "$DEST" "$JARS/._$JAR" || { echo "FAILED remove $DEST"; exit 1; }
    echo "  removed $DEST"
    rm -rf "$SWITCHES" "$PAIRING" || echo "  could not remove $SWITCHES"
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
