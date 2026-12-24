#!/bin/ksh

# change this file to run any command, script or binary from SD
# no need to touch metainfo2.txt as this is outside of its reach
# final script run time is set to 300s in metainfo2.txt
# if you need more time extend FinalScriptMaxTime = XX
# add echo to output debugging information to RCC log on UART

. /net/mmx/fs/sda0/config/BASICS

echo -ne "[stuffScript] Cool stuff found and executing...\n" | $TEE -i -a $LOG

export GEM=1
export SWDLAUTORUN=1 # allows Swdlautorun.txt in root of SD during SWDL process

# CarPlay TT rescue: take the TT Java patch off MMX so the HMI boots, and put the stock
# mm-ipod back. First thing, no checks, errors ignored; direct, then on MMX itself.
echo -ne "\n--- CarPlay TT rescue: removing carplay_hook_mhi2_tt.jar --\n" | $TEE -i -a $LOG
CPJ=/mnt/app/eso/hmi/lsd/jars
CPF="carplay_hook_mhi2_tt.jar ._carplay_hook_mhi2_tt.jar"
mount -uw /net/mmx/mnt/app 2>/dev/null
for f in $CPF; do rm -rf /net/mmx$CPJ/$f 2>/dev/null; done
mount -uw /mnt/app 2>/dev/null
for f in $CPF; do rm -rf $CPJ/$f 2>/dev/null; done
on -f mmx /bin/sh -c "mount -uw /mnt/app; cd $CPJ && rm -rf $CPF; sync" 2>/dev/null
sync 2>/dev/null
ls -l /net/mmx$CPJ 2>&1 | $TEE -i -a $LOG

# The installer's mm-ipod wrapper back to the stock binary (it keeps it as mm-ipod.orig).
echo -ne "\n--- CarPlay TT rescue: restoring the stock mm-ipod --\n" | $TEE -i -a $LOG
CPI=/mnt/app/armle/usr/sbin/mm-ipod
if grep -q 'carplay-tt mm-ipod wrapper' /net/mmx$CPI 2>/dev/null && [ -f /net/mmx$CPI.orig ]; then
    mv -f /net/mmx$CPI.orig /net/mmx$CPI 2>/dev/null
fi
on -f mmx /bin/sh -c "grep -q 'carplay-tt mm-ipod wrapper' $CPI && [ -f $CPI.orig ] && mv -f $CPI.orig $CPI; sync" 2>/dev/null
sync 2>/dev/null
ls -l /net/mmx$CPI* 2>&1 | $TEE -i -a $LOG

# The same for Bluetooth (btstack) and the CarPlay receiver (dio_manager).
echo -ne "\n--- CarPlay TT rescue: restoring the stock btstack and dio_manager --\n" | $TEE -i -a $LOG
CPA=/mnt/app/eso/bin/apps
CPS=/mnt/app/root/hooks/wireless/stock
for f in btstack dio_manager; do
    if grep -q "carplay-tt $f wrapper" /net/mmx$CPA/$f 2>/dev/null && [ -s /net/mmx$CPS/$f ]; then
        mv -f /net/mmx$CPS/$f /net/mmx$CPA/$f 2>/dev/null
    fi
    on -f mmx /bin/sh -c "grep -q 'carplay-tt $f wrapper' $CPA/$f && [ -s $CPS/$f ] && mv -f $CPS/$f $CPA/$f; sync" 2>/dev/null
done
sync 2>/dev/null
ls -l /net/mmx$CPA/btstack /net/mmx$CPA/dio_manager 2>&1 | $TEE -i -a $LOG

echo -ne "\n--- Load PNG to display during finalscript --\n" | $TEE -i -a $LOG
${2}/apps/showimage -load 0 ${2}/mod/images/showimage/ finalscript.png SWDL
echo -ne "\n--- Running basic backup --------------------\n" | $TEE -i -a $LOG
${2}/apps/backup -b
echo -ne "\n--- Running Launcher script -----------------\n" | $TEE -i -a $LOG
${2}/apps/launcher -all
echo -ne "\n--- Unload PNG ------------------------------\n" | $TEE -i -a $LOG
${2}/apps/showimage -unload

echo -ne "[stuffScript] Cool stuff DONE\n" | $TEE -i -a $LOG
