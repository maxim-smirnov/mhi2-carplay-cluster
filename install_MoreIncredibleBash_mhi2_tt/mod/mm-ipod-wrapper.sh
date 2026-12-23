#!/bin/sh
# carplay-tt mm-ipod wrapper
# The TT card installs this in place of /mnt/app/armle/usr/sbin/mm-ipod and keeps the stock
# binary next to it as mm-ipod.orig. usblauncher starts it on every phone plug. It runs the
# stock mm-ipod with all of its arguments, with the iAP2 capture library preloaded, and
# starts the maneuver renderer once (it then keeps running).
#   /mnt/app/carplay_tt_nocapture  run the stock mm-ipod as it is
#   /mnt/app/carplay_tt_norender   do not start the renderer
# Switches of the CarPlay settings page, files in /mnt/persist/carplay_tt:
#   carplay_tt_rgi      also ask the phone for route guidance: advertise the route-guidance
#                       message IDs through iap2-rgi.cfg
#   carplay_tt_dest     also offer "Share with Audi" in Apple Maps, through iap2-dest.cfg
#                       (iap2-rgi-dest.cfg with carplay_tt_rgi)
#   carplay_tt_vehicle  also send wheel speed, range, outside temperature and the fuel warning
#                       to the phone, through iap2*-vehicle.cfg
#   carplay_tt_diesel   the car is a diesel (Maps then looks for diesel)
# A change takes effect on the next phone plug.
REAL=/mnt/app/armle/usr/sbin/mm-ipod.orig
HOOKS=/mnt/app/root/hooks
SWITCHES=/mnt/persist/carplay_tt
LIB=$HOOKS/libcarplay_iap2_capture.so
STOCK_CFG=/etc/mm/iap2.cfg
RENDERER=$HOOKS/maneuver_render
RENDERER_PID=/tmp/carplay_maneuver_render.pid
PROC=${CARPLAY_PROC:-/proc}

# QNX names a process's binary in /proc/<pid>/exefile; a reused pid is not ours.
renderer_running() {
    pid=
    [ -r "$RENDERER_PID" ] && read -r pid < "$RENDERER_PID"
    [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null &&
        [ "$(cat "$PROC/$pid/exefile" 2>/dev/null)" = "$RENDERER" ]
}

if [ -x "$RENDERER" ] && [ ! -e /mnt/app/carplay_tt_norender ] && ! renderer_running; then
    # Its own environment: none of the capture variables, the library path of startup.sh
    # (libGLESv2 loads the shader compiler from /mnt/app/root/lib-target).
    (
        unset LD_PRELOAD MHI2_MM_IPOD_CAPTURE MHI2_RGI_SUBSCRIBE MHI2_DEST_SHARE MHI2_VEHICLE_DATA MHI2_IAP2_DEVICE
        LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
        export LD_LIBRARY_PATH
        # /tmp is RAM: keep this run's log and the previous one.
        mv -f /tmp/maneuver_render.log /tmp/maneuver_render.log.1 2>/dev/null
        exec "$RENDERER" < /dev/null > /tmp/maneuver_render.log 2>&1
    ) &
    echo $! > "$RENDERER_PID"
fi

if [ -e /mnt/app/carplay_tt_nocapture ] || [ ! -r "$LIB" ]; then
    exec "$REAL" "$@"
fi

MHI2_MM_IPOD_CAPTURE=1
LD_PRELOAD=$LIB${LD_PRELOAD:+:$LD_PRELOAD}
export MHI2_MM_IPOD_CAPTURE LD_PRELOAD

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
    # mm-ipod's node is /dev/ipod# unless usblauncher passes -m.
    MHI2_IAP2_DEVICE=${MHI2_IAP2_DEVICE:-/dev/ipod0}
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
