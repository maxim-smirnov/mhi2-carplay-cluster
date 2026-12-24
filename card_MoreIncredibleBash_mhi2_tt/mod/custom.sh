#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.  QNX 6.5 /bin/sh is ksh.
# The Audi TT card: installer, tools and uninstaller in one.
#   first run     saves the stock state to <card>/tt_logs/, installs, turns full logs on
#   later runs    save logs to <card>/tt_logs/ and print a summary
# A card with another version installs again. mod/action.txt can ask for uninstall or install.
# Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
set -u
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
unset LD_PRELOAD

case $0 in */*) D=${0%/*} ;; *) D=. ;; esac
D=$(cd "$D" && pwd) || exit 1

# GEM runs on MMX. Forward a manual RCC launch.
if [ ! -d /mnt/app/eso/hmi/lsd ] && [ -d /net/mmx/mnt/app/eso/hmi/lsd ]; then
    exec on -f mmx /bin/sh "$D/custom.sh"
fi

APP=/mnt/app
JAR=$APP/eso/hmi/lsd/jars/carplay_hook_mhi2_tt.jar
STAMP=/mnt/persist/carplay_tt/installed     # the uninstall removes this folder
LOG=/tmp/carplay_tt_install.log             # the tools copy /tmp/carplay_*
CARPLAY_CARD=${D%/mod}
export CARPLAY_CARD
if [ -z "${CARPLAY_MICROPYTHON:-}" ] && [ -f "$CARPLAY_CARD/apps/sbin/beta/micropython" ]; then
    CARPLAY_MICROPYTHON=$CARPLAY_CARD/apps/sbin/beta/micropython
    export CARPLAY_MICROPYTHON
fi

# first_word <file>: of the first line that is not empty or a comment. A file saved on
# Windows ends its lines in CR.
first_word() {
    [ -r "$1" ] || return 0
    while read -r w rest || [ -n "${w:-}" ]; do
        w=${w%%[!A-Za-z]*}
        [ -n "$w" ] && { echo "$w"; return 0; }
    done < "$1"
}
line() { l=; [ -r "$1" ] && read -r l < "$1"; echo "$l"; }

ACTION=$(first_word "$D/action.txt")
VERSION=$(line "$D/install/carplay/VERSION")
[ -n "$VERSION" ] || { echo "FAILED: the card is incomplete (copy mod/ again) - nothing was done"; exit 1; }
case ${ACTION:-auto} in
auto)
    # The same version counts as installed even without the jar: the rescue card removes it,
    # and installing again by itself would bring the trouble back.
    if [ "$(line "$STAMP")" = "$VERSION" ]; then ACTION=tools; else ACTION=install; fi ;;
install|uninstall) ;;
*)
    echo "FAILED: mod/action.txt must say auto, install or uninstall"
    echo "        (it says: $ACTION) - nothing was done"
    exit 1 ;;
esac

case $ACTION in
tools)
    [ -e "$JAR" ] || echo "note: the jar was removed; to install again write install in mod/action.txt"
    exec /bin/sh "$D/tools/custom.sh" ;;
install)
    echo "Installing. Takes a few minutes, leave the card in..."
    /bin/sh "$D/tools/custom.sh" > /dev/null 2>&1       # the state before
    /bin/sh "$D/install/custom.sh" > "$LOG" 2>&1
    rc=$?
    cat "$LOG"
    if [ $rc = 0 ]; then
        mount -uw $APP 2>/dev/null
        : > "$APP/carplay_verbose"
        # Without M.I.B.'s files on the card wireless is missing: the next run tries again.
        if grep -q 'no M.I.B. micropython' "$LOG"; then
            rm -f "$STAMP"
        else
            mkdir -p "${STAMP%/*}" && echo "$VERSION" > "$STAMP" || echo "note: could not write $STAMP"
        fi
        sync
    fi
    /bin/sh "$D/tools/custom.sh"
    [ $rc = 0 ] && echo "INSTALLED. Restart the unit." || echo "INSTALL FAILED, see above and tt_logs/."
    exit $rc ;;
uninstall)
    /bin/sh "$D/tools/custom.sh" > /dev/null 2>&1       # the last logs
    /bin/sh "$D/uninstall/custom.sh" || exit 1
    for m in carplay_verbose carplay_tt_norgi carplay_tt_nocapture carplay_tt_norender carplay_tt_nokdk; do
        rm -f "$APP/$m"
    done
    sync ;;
esac
