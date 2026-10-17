#!/bin/sh
# carplay-tt mm-ipod wrapper
# The TT card installs this in place of /mnt/app/armle/usr/sbin/mm-ipod and keeps the stock
# binary next to it as mm-ipod.orig. usblauncher starts it on every phone plug. It runs the
# stock mm-ipod with all of its arguments, with the iAP2 capture library preloaded.
#   /mnt/app/carplay_tt_nocapture  run the stock mm-ipod as it is
#   /mnt/app/carplay_tt_rgi        also ask the phone for route guidance: advertise the
#                                  route-guidance message IDs through iap2-rgi.cfg
# A change takes effect on the next phone plug.
REAL=/mnt/app/armle/usr/sbin/mm-ipod.orig
HOOKS=/mnt/app/root/hooks
LIB=$HOOKS/libcarplay_iap2_capture.so
CFG=$HOOKS/iap2-rgi.cfg
STOCK_CFG=/etc/mm/iap2.cfg

if [ -e /mnt/app/carplay_tt_nocapture ] || [ ! -r "$LIB" ]; then
    exec "$REAL" "$@"
fi

MHI2_MM_IPOD_CAPTURE=1
LD_PRELOAD=$LIB${LD_PRELOAD:+:$LD_PRELOAD}
export MHI2_MM_IPOD_CAPTURE LD_PRELOAD

if [ -e /mnt/app/carplay_tt_rgi ] && [ -r "$CFG" ]; then
    MHI2_RGI_SUBSCRIBE=1
    # mm-ipod's node is /dev/ipod# unless usblauncher passes -m.
    MHI2_IAP2_DEVICE=${MHI2_IAP2_DEVICE:-/dev/ipod0}
    export MHI2_RGI_SUBSCRIBE MHI2_IAP2_DEVICE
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
