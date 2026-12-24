#!/bin/sh
# carplay-tt mm-ipod wrapper
# The TT card installs this in place of /mnt/app/armle/usr/sbin/mm-ipod and keeps the stock
# binary next to it as mm-ipod.orig. usblauncher starts it on every phone plug. It runs the
# stock mm-ipod with all of its arguments, with the iAP2 capture library preloaded, and
# starts the maneuver renderer and, when switched on, the touchpad cursor once (they then keep
# running).
#   /mnt/app/carplay_tt_nocapture  run the stock mm-ipod as it is
#   /mnt/app/carplay_tt_norender   do not start the renderer or the cursor
# Switches of the CarPlay settings page, files in /mnt/persist/carplay_tt:
#   carplay_tt_rgi      also ask the phone for route guidance: advertise the route-guidance
#                       message IDs through iap2-rgi.cfg
#   carplay_tt_dest     also offer "Share with Audi" in Apple Maps, through iap2-dest.cfg
#                       (iap2-rgi-dest.cfg with carplay_tt_rgi)
#   carplay_tt_vehicle  also send wheel speed, range, outside temperature and the fuel warning
#                       to the phone, through iap2*-vehicle.cfg
#   carplay_tt_diesel   the car is a diesel (Maps then looks for diesel)
#   carplay_tt_cursor   the touchpad moves a cursor: start its window
#   carplay_tt_cover    fetch the cover of the song from the phone for the media tab
#   carplay_tt_calls    CarPlay calls in the Virtual Cockpit
# A change takes effect on the next phone plug.
# wireless-start.sh calls it with the one argument carplay-tt-windows: only start the windows.
REAL=/mnt/app/armle/usr/sbin/mm-ipod.orig
HOOKS=/mnt/app/root/hooks
SWITCHES=/mnt/persist/carplay_tt
LIB=$HOOKS/libcarplay_iap2_capture.so
STOCK_CFG=/etc/mm/iap2.cfg
PROC=${CARPLAY_PROC:-/proc}

# start_once <name>: a window program from $HOOKS, unless it already runs.
start_once() {
    PROGRAM=$HOOKS/$1 PIDFILE=/tmp/carplay_$1.pid LOG=/tmp/$1.log
    [ -x "$PROGRAM" ] || return 0
    # QNX names a process's binary in /proc/<pid>/exefile; a reused pid is not ours.
    pid=
    [ -r "$PIDFILE" ] && read -r pid < "$PIDFILE"
    [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null &&
        [ "$(cat "$PROC/$pid/exefile" 2>/dev/null)" = "$PROGRAM" ] && return 0
    # Its own environment: none of the capture variables, the library path of startup.sh
    # (libGLESv2 loads the shader compiler from /mnt/app/root/lib-target).
    (
        unset LD_PRELOAD MHI2_MM_IPOD_CAPTURE MHI2_RGI_SUBSCRIBE MHI2_DEST_SHARE MHI2_VEHICLE_DATA MHI2_COVER_ART MHI2_CALLS MHI2_IAP2_DEVICE
        LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
        export LD_LIBRARY_PATH
        # /tmp is RAM: keep this run's log and the previous one.
        mv -f "$LOG" "$LOG.1" 2>/dev/null
        exec "$PROGRAM" < /dev/null > "$LOG" 2>&1
    ) &
    echo $! > "$PIDFILE"
}

if [ ! -e /mnt/app/carplay_tt_norender ]; then
    start_once maneuver_render
    [ -e $SWITCHES/carplay_tt_cursor ] && start_once touch_cursor
fi
[ "$1" = carplay-tt-windows ] && exit 0

if [ -e /mnt/app/carplay_tt_nocapture ] || [ ! -r "$LIB" ]; then
    exec "$REAL" "$@"
fi

MHI2_MM_IPOD_CAPTURE=1
LD_PRELOAD=$LIB${LD_PRELOAD:+:$LD_PRELOAD}
export MHI2_MM_IPOD_CAPTURE LD_PRELOAD

# mm-ipod's node is /dev/ipod# unless usblauncher passes -m.
DEVICE=${MHI2_IAP2_DEVICE:-/dev/ipod0}
if [ -e $SWITCHES/carplay_tt_cover ]; then
    MHI2_COVER_ART=1 MHI2_IAP2_DEVICE=$DEVICE
    export MHI2_COVER_ART MHI2_IAP2_DEVICE
fi
if [ -e $SWITCHES/carplay_tt_calls ]; then
    MHI2_CALLS=1 MHI2_IAP2_DEVICE=$DEVICE
    export MHI2_CALLS MHI2_IAP2_DEVICE
fi

WANT=
[ -e $SWITCHES/carplay_tt_rgi ] && WANT=-rgi
[ -e $SWITCHES/carplay_tt_dest ] && WANT=$WANT-dest
[ -e $SWITCHES/carplay_tt_vehicle ] && WANT=$WANT-vehicle
CFG=$HOOKS/iap2$WANT.cfg
if [ -n "$WANT" ] && [ -r "$CFG" ]; then
    case $WANT in *-rgi*) MHI2_RGI_SUBSCRIBE=1; export MHI2_RGI_SUBSCRIBE ;; esac
    case $WANT in *-dest*) MHI2_DEST_SHARE=1; export MHI2_DEST_SHARE ;; esac
    case $WANT in *-vehicle)
        MHI2_VEHICLE_DATA=1 IAP2_VEHICLE_STATUS=on IAP2_VEHICLE_SPEED=on IAP2_VEHICLE_ENGINE=gasoline
        [ -e $SWITCHES/carplay_tt_diesel ] && IAP2_VEHICLE_ENGINE=diesel
        export MHI2_VEHICLE_DATA IAP2_VEHICLE_STATUS IAP2_VEHICLE_SPEED IAP2_VEHICLE_ENGINE ;;
    esac
    MHI2_IAP2_DEVICE=$DEVICE
    export MHI2_IAP2_DEVICE
    # Point the driver's config= option at the prepared copy; leave every other argument,
    # and the CarLife config, as usblauncher passed them.
    n=$#
    for a; do
        case $a in
        *config=$STOCK_CFG|*config=$STOCK_CFG,*)
            a=${a%%config=$STOCK_CFG*}config=$CFG${a#*config=$STOCK_CFG} ;;
        esac
        set -- "$@" "$a"
    done
    shift $n
fi

exec "$REAL" "$@"
