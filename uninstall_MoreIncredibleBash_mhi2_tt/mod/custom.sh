#!/bin/sh
# M.I.B. -> Advanced Settings -> Run Custom Script.  QNX 6.5 /bin/sh is ksh.
# Self-contained MHI2 TT uninstaller: removes the one jar we added. Idempotent.
# Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
set -u
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
unset LD_PRELOAD

case $0 in */*) D=${0%/*} ;; *) D=. ;; esac
D=$(cd "$D" && pwd) || exit 1

# GEM runs on MMX. Forward a manual RCC launch (false once on MMX -> no loop).
if [ ! -d /mnt/app/eso/hmi/lsd ] && [ -d /net/mmx/mnt/app/eso/hmi/lsd ]; then
    exec on -f mmx /bin/sh "$D/custom.sh" "$@"
fi

JARS=/mnt/app/eso/hmi/lsd/jars
JAR=carplay_hook_mhi2_tt.jar

echo "custom.sh: CarPlay (MHI2 TT) uninstall"
echo "Remounting app read-write..."
mount -uw /mnt/app 2>/dev/null || { echo "FAILED remount app"; exit 1; }

if [ -e "$JARS/$JAR" ]; then
    rm -f "$JARS/$JAR" "$JARS/._$JAR" || { echo "FAILED remove $JARS/$JAR"; exit 1; }
    echo "  removed $JARS/$JAR"
else
    echo "  nothing to remove"
fi
sync
echo "DONE (uninstall). Reboot the HU."
