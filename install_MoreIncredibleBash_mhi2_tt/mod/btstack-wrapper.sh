#!/bin/sh
# carplay-tt btstack wrapper
# The TT card installs this in place of /mnt/app/eso/bin/apps/btstack. connectivity_launcher
# starts it at boot and again whenever Bluetooth has to restart. It becomes one of two binaries,
# both named btstack because the launcher looks the process up by that name:
#   wireless/stock/btstack  the unit's own binary
#   wireless/btstack        the same with the CarPlay Bluetooth service, made on the unit
# The second one runs only with the switch carplay_tt_wireless, and not after it has started
# three times since boot: then Bluetooth goes back to the stock binary until the next restart.
HOOKS=/mnt/app/root/hooks/wireless
SWITCH=/mnt/persist/carplay_tt/carplay_tt_wireless
STARTS=/tmp/carplay_btstack.starts
LOG=/tmp/carplay_wireless.log

BIN=$HOOKS/stock/btstack
if [ -e "$SWITCH" ] && [ -x "$HOOKS/btstack" ] && [ -x "$HOOKS/wireless-daemon" ]; then
    n=0
    [ -r "$STARTS" ] && read -r n < "$STARTS"
    case $n in ''|*[!0-9]*) n=0 ;; esac
    n=$((n+1))
    echo $n > "$STARTS"
    if [ $n -le 3 ]; then
        BIN=$HOOKS/btstack
        # Keeps running after this script becomes btstack; a second copy leaves at once.
        /bin/sh "$HOOKS/wireless-start.sh" < /dev/null >> "$LOG" 2>&1 &
    else
        echo "[btstack] start $n since boot: running the stock binary" >> "$LOG"
    fi
fi
exec "$BIN" "$@"
