#!/bin/sh
# carplay-tt dio_manager wrapper
# The TT card installs this in place of /mnt/app/eso/bin/apps/dio_manager. The Smartphone
# Integrator starts it when a phone is plugged in. The wireless receiver is a second copy of the
# same program, and both use the same services and ports, so the cable takes over: this stops the
# wireless copy, then becomes the unit's own binary. wireless-start.sh waits while it runs.
RECEIVER=/tmp/carplay_receiver.pid
echo $$ > /tmp/carplay_cable.pid
pid=
[ -r "$RECEIVER" ] && read -r pid < "$RECEIVER"
if [ -n "$pid" ] && kill "$pid" 2>/dev/null; then
    n=0
    while kill -0 "$pid" 2>/dev/null; do
        n=$((n+1))
        [ $n = 3 ] && kill -9 "$pid" 2>/dev/null
        [ $n -gt 5 ] && break
        sleep 1
    done
    slay -f mdnsd 2>/dev/null
fi
exec /mnt/app/root/hooks/wireless/stock/dio_manager "$@"
