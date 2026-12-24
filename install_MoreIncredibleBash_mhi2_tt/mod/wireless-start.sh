#!/bin/sh
# carplay-tt wireless daemon loop, started by the btstack wrapper.
# Reads the unit's hotspot settings into a private file and keeps two programs running: the iAP2
# daemon, which gives the phone the hotspot details over Bluetooth, and the unit's own CarPlay
# receiver, which then talks to the phone over the hotspot (picture, controls and sound). The
# receiver also gets the phone's messages from the daemon: song, calls, route guidance and so on,
# with the same switches as on the cable (mm-ipod-wrapper.sh). A change takes effect after the
# running CarPlay session.
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export PATH
HOOKS=/mnt/app/root/hooks/wireless
SWITCHES=/mnt/persist/carplay_tt
SWITCH=$SWITCHES/carplay_tt_wireless
SETTINGS=$SWITCHES/wireless.env
LIB=/mnt/app/root/hooks/libcarplay_iap2_capture.so
CABLE=/mnt/app/armle/usr/sbin/mm-ipod
SESSION=/tmp/carplay_wireless_session
DAEMON_SWITCHES=/tmp/carplay_daemon.switches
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

# The receiver's settings: the unit's own, with the hotspot in place of the cable's interface.
RECEIVER=/tmp/carplay_receiver
mkdir -p "$RECEIVER" 2>/dev/null
sed 's/carplay0/uap0/' "${STOCK_DIO_JSON:-/etc/eso/production/dio_manager.json}" > "$RECEIVER/dio_manager.json"

running() {
    pid=
    [ -r "$1" ] && read -r pid < "$1"
    [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null
}

# Sets the variables of the switches for the receiver.
receiver_switches() {
    unset MHI2_RGI_SUBSCRIBE MHI2_DEST_SHARE MHI2_VEHICLE_DATA MHI2_COVER_ART MHI2_CALLS CARPLAY_PHONE_LIBRARY
    [ -e /mnt/app/carplay_tt_nocapture ] || [ ! -r "$LIB" ] || export CARPLAY_PHONE_LIBRARY=$LIB
    [ -e $SWITCHES/carplay_tt_rgi ] && export MHI2_RGI_SUBSCRIBE=1
    [ -e $SWITCHES/carplay_tt_dest ] && export MHI2_DEST_SHARE=1
    [ -e $SWITCHES/carplay_tt_cover ] && export MHI2_COVER_ART=1
    [ -e $SWITCHES/carplay_tt_calls ] && export MHI2_CALLS=1
    if [ -e $SWITCHES/carplay_tt_vehicle ]; then
        export MHI2_VEHICLE_DATA=1 IAP2_VEHICLE_STATUS=on IAP2_VEHICLE_SPEED=on IAP2_VEHICLE_ENGINE=gasoline
        [ -e $SWITCHES/carplay_tt_diesel ] && export IAP2_VEHICLE_ENGINE=diesel
    fi
}

# What the daemon offers the phone: the same.
daemon_switches() {
    export IAP2_DESTINATION_SHARING=off CP_ROUTE_GUIDANCE=off CP_VEHICLE_DATA=off IAP2_VEHICLE_ENGINE=gasoline
    export IAP2_MAPS_DISPLAY_NAME=Audi
    [ -e /mnt/app/carplay_tt_nocapture ] || [ ! -r "$LIB" ] && return
    [ -e $SWITCHES/carplay_tt_rgi ] && export CP_ROUTE_GUIDANCE=on
    [ -e $SWITCHES/carplay_tt_dest ] && export IAP2_DESTINATION_SHARING=on
    [ -e $SWITCHES/carplay_tt_vehicle ] && export CP_VEHICLE_DATA=on
    [ -e $SWITCHES/carplay_tt_diesel ] && export IAP2_VEHICLE_ENGINE=diesel
}

# An idle receiver ends only its name service when asked to stop, so it may need more.
end_receiver() {
    kill $receiver 2>/dev/null
    t=0
    while [ $t -lt 3 ] && kill -0 $receiver 2>/dev/null; do sleep 1; t=$((t+1)); done
    kill -9 $receiver 2>/dev/null
    slay -f mdnsd 2>/dev/null
}

# Runs beside the daemon. A phone on the cable has its own dio_manager (dio-wrapper.sh), so this
# waits for it to end. The receiver also ends after every CarPlay session and starts again here;
# one that fails three times in a row is left alone until restart.
receiver_loop() {
    n=0
    while [ -e "$SWITCH" ] && [ $n -lt 3 ]; do
        if [ -s "$SETTINGS" ] && ! running /tmp/carplay_cable.pid; then
            echo "[wireless] starting the receiver"
            rm -f $SESSION
            set -- $SWITCHES/carplay_tt_*
            switches=$*
            # The daemon may have started with other switches, before the cable was in use.
            running /tmp/carplay_daemon.pid && read -r had < $DAEMON_SWITCHES &&
                [ "$had" != "$switches" ] && kill $pid
            # The maneuver and cursor windows, which the cable starts with its mm-ipod.
            grep -q 'carplay-tt mm-ipod wrapper' $CABLE 2>/dev/null && sh $CABLE carplay-tt-windows
            # The name service that announces the car on the hotspot.
            sh /etc/scripts/mdnsd.sh
            MDNS_DIRECTLINK_IFACE=uap0 mdnsd
            (
                LD_LIBRARY_PATH=/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib:/lib
                LD_PRELOAD=$HOOKS/libcarplay_receiver.so
                IPL_CONFIG_DIR_DIO_MANAGER=$RECEIVER CARPLAY_DIO_OWNER_MODE=wireless
                export LD_LIBRARY_PATH LD_PRELOAD IPL_CONFIG_DIR_DIO_MANAGER CARPLAY_DIO_OWNER_MODE
                receiver_switches
                exec "$HOOKS/stock/dio_manager" > /dev/null 2>&1
            ) &
            receiver=$!
            echo $receiver > /tmp/carplay_receiver.pid
            while kill -0 $receiver 2>/dev/null; do
                set -- $SWITCHES/carplay_tt_*
                # Switched off: nothing else would end it.
                if [ ! -e "$SWITCH" ]; then end_receiver
                elif [ "$*" != "$switches" ] && [ ! -e $SESSION ]; then end_receiver
                fi
                sleep 2
            done
            wait $receiver
            rc=$?
            echo "[wireless] the receiver ended ($rc)"
            rm -f /tmp/carplay_receiver.pid $SESSION
            set -- $SWITCHES/carplay_tt_*
            if [ "$*" != "$switches" ]; then
                echo "[wireless] the settings changed"
                rc=0
                running /tmp/carplay_daemon.pid && kill $pid
            fi
            if [ $rc = 0 ]; then n=0; elif ! running /tmp/carplay_cable.pid; then n=$((n+1)); fi
        fi
        sleep 1
    done
}
[ -f "$HOOKS/libcarplay_receiver.so" ] && [ -x "$HOOKS/stock/dio_manager" ] && receiver_loop &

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
        # The MMI's phone list (TtWireless): which phone, a phone picked there, known phones.
        CP_HMI_LINK=/tmp CARPLAY_SI_POLICY_PATH=/mnt/persist/carplay_tt/wireless_policy.conf
        export CP_HMI_LINK CARPLAY_SI_POLICY_PATH
        daemon_switches
        set -- $SWITCHES/carplay_tt_*
        echo "$*" > $DAEMON_SWITCHES
        exec "$HOOKS/wireless-daemon"
    ) &
    daemon=$!
    echo $daemon > /tmp/carplay_daemon.pid
    wait $daemon
    say "the daemon ended ($?)"
    rm -f /tmp/carplay_daemon.pid
    sleep 5
done
echo "[wireless] switched off"
rm -f "$PIDFILE"
