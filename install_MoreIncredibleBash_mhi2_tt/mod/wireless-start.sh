#!/bin/sh
# carplay-tt wireless daemon loop, started by the btstack wrapper.
# Reads the unit's hotspot settings into a private file and keeps the iAP2 daemon running.
# Bluetooth part only: the phone identifies the car, checks its authentication chip and gets the
# hotspot details. No AirPlay receiver answers yet, so CarPlay itself does not start.
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
HOOKS=/mnt/app/root/hooks/wireless
SWITCH=/mnt/persist/carplay_tt/carplay_tt_wireless
SETTINGS=/mnt/persist/carplay_tt/wireless.env
PIDFILE=/tmp/carplay_wireless.pid
PROC=${CARPLAY_PROC:-/proc}

pid=
[ -r "$PIDFILE" ] && read -r pid < "$PIDFILE"
[ -n "$pid" ] && [ "$pid" != $$ ] && kill -0 "$pid" 2>/dev/null &&
    [ -d "$PROC/$pid" ] && exit 0
echo $$ > "$PIDFILE"

LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
export LD_LIBRARY_PATH
unset LD_PRELOAD

# The daemon takes the car's identity from dio_manager.json, but the TT's has no display name.
# Give it a copy with the identity the unit uses over USB, from iap2.cfg.
IDENTITY=/tmp/carplay_identity
name= manufacturer= firmware=
while IFS='=' read -r key value; do
    case $key in
    '[transport]'*) break ;;
    name) name=$value ;;
    manufacturer) manufacturer=$value ;;
    firmware_version) firmware=$value ;;
    esac
done < "${STOCK_IAP2:-/etc/mm/iap2.cfg}"
# /tmp is shared memory: no directories there, but a name may hold a slash.
mkdir -p "$IDENTITY" 2>/dev/null
echo "{\"iap2\":{\"accessoryIdentification\":{\"displayName\":\"${name:-AUDI MMI}\",\"manufacturer\":\"${manufacturer:-HARMAN}\",\"firmwareVersion\":\"${firmware:-1.0.0}\"}}}" \
    > "$IDENTITY/dio_manager.json"
IPL_CONFIG_DIR_DIO_MANAGER=$IDENTITY
export IPL_CONFIG_DIR_DIO_MANAGER

last=
say() { [ "$1" = "$last" ] || echo "[wireless] $1"; last=$1; }

while [ -e "$SWITCH" ]; do
    # 76: the hotspot is off in the MMI. Anything else but 0: not ready yet.
    "$HOOKS/wireless_autoconf" --output "$SETTINGS" 2> /tmp/carplay_autoconf.log
    rc=$?
    if [ $rc = 76 ]; then say "the hotspot is off"; sleep 15; continue; fi
    if [ $rc != 0 ]; then say "no hotspot settings yet ($rc): $(cat /tmp/carplay_autoconf.log)"; sleep 5; continue; fi
    say "starting the daemon"
    (
        . "$SETTINGS"
        CP_MODEL=MHI2-TT CP_HARDWARE=MHI2 CP_SERIAL=MHI2-TT-${CP_SERIAL#MHI2Q-} CP_AIRPLAY_PORT=5000
        # The hotspot keeps its transmit power and queue settings.
        CP_WIFI_TX_POWER=${CP_WIFI_TX_POWER:-off} CP_WIFI_WMM_TUNE=${CP_WIFI_WMM_TUNE:-0}
        export CP_MODEL CP_HARDWARE CP_SERIAL CP_AIRPLAY_PORT CP_WIFI_TX_POWER CP_WIFI_WMM_TUNE
        exec "$HOOKS/wireless-daemon"
    )
    say "the daemon ended ($?)"
    sleep 5
done
echo "[wireless] switched off"
rm -f "$PIDFILE"
