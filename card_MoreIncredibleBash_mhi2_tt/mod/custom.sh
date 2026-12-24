#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.  QNX 6.5 /bin/sh is ksh.
# The Audi TT card: installer, tools and uninstaller in one.
#   first run     copies every stock file that will change to <card>/backup/, saves the state to
#                 <card>/tt_logs/, installs, turns full logs on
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
# ---- Backup ------------------------------------------------------------------
# The files the install changes. The unit keeps its own copy of the three programs and the mark
# that takes the firewall lines out again; this is a second copy, off the unit.
BACKUP=$CARPLAY_CARD/backup
SBIN=$APP/armle/usr/sbin
APPS=$APP/eso/bin/apps
STOCK=$APP/root/hooks/wireless/stock
ETC=/mnt/system/etc
ORIGINALS="$SBIN/mm-ipod $APPS/btstack $APPS/dio_manager $ETC/pf.conf $ETC/pf.ecm0.conf $ETC/pf.mlan0.conf $ETC/pf.ppp0.conf"
kept() { case $1 in */mm-ipod) echo "$1.orig" ;; *) echo "$STOCK/${1##*/}" ;; esac; }
wrapped() { grep -q "carplay-tt ${1##*/} wrapper" "$1" 2>/dev/null; }
size() { echo $(wc -c < "$1" 2>/dev/null); }

# save_originals: one that is on the card already stays, so a later run cannot replace it.
save_originals() {
    mkdir -p "$BACKUP" 2>/dev/null && : > "$BACKUP/.test" 2>/dev/null || mount -uw "$CARPLAY_CARD" 2>/dev/null
    mkdir -p "$BACKUP" || return 1
    rm -f "$BACKUP/.test"
    for f in $ORIGINALS; do
        to=$BACKUP/${f##*/}
        [ -f "$f" ] && [ ! -s "$to" ] || continue
        from=$f
        wrapped "$f" && from=$(kept "$f")
        case $f in
        *.conf) sed '/carplay-tt$/d' "$from" > "$to.new" && [ -s "$to.new" ] ;;
        *) cp "$from" "$to.new" && [ "$(size "$from")" = "$(size "$to.new")" ] ;;
        esac && mv -f "$to.new" "$to" || { rm -f "$to.new"; echo "FAILED copy $f to $to"; return 1; }
        echo "  backup of $f"
    done
    sync
}
# lost_originals: puts back the unit's own copy of a program from the card, for the uninstall.
lost_originals() {
    for f in $SBIN/mm-ipod $APPS/btstack $APPS/dio_manager; do
        k=$(kept "$f")
        wrapped "$f" && [ ! -s "$k" ] && [ -s "$BACKUP/${f##*/}" ] || continue
        mount -uw $APP 2>/dev/null
        mkdir -p "${k%/*}" && cp "$BACKUP/${f##*/}" "$k" && chmod 755 "$k" &&
            echo "  $k was missing: taken from the card"
    done
}

# Two M.I.B. functions can undo a part later: its SSH installer writes the firewall files again
# from its own copy, and its NavActiveIgnore.jar replaces a class this build relies on.
undone() {
    for j in NavActiveIgnore.jar navignore_audi.jar navignore_vw.jar; do
        [ -e "${JAR%/*}/$j" ] && { why=$j; return 0; }
    done
    wrapped "$APPS/btstack" || return 1
    for f in $ORIGINALS; do
        case $f in *.conf) ;; *) continue ;; esac
        [ -f "$f" ] && ! grep -q 'carplay-tt$' "$f" && { why=${f##*/}; return 0; }
    done
    return 1
}

line() { l=; [ -r "$1" ] && read -r l < "$1"; echo "$l"; }

ACTION=$(first_word "$D/action.txt")
VERSION=$(line "$D/install/carplay/VERSION")
[ -n "$VERSION" ] || { echo "FAILED: the card is incomplete (copy mod/ again) - nothing was done"; exit 1; }
case ${ACTION:-auto} in
auto)
    # The same version counts as installed even without the jar: the rescue card removes it,
    # and installing again by itself would bring the trouble back.
    if [ "$(line "$STAMP")" != "$VERSION" ]; then ACTION=install
    elif [ -e "$JAR" ] && undone; then
        echo "Another tool undid a part of the install: $why. Repairing."
        ACTION=install
    else ACTION=tools; fi ;;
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
    save_originals || { echo "FAILED: no backup on the card, so nothing was installed"
                        echo "        (is the card full or write-protected?)"; exit 1; }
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
    lost_originals
    /bin/sh "$D/uninstall/custom.sh" || exit 1
    for m in carplay_verbose carplay_tt_norgi carplay_tt_nocapture carplay_tt_norender carplay_tt_nokdk; do
        rm -f "$APP/$m"
    done
    sync ;;
esac
