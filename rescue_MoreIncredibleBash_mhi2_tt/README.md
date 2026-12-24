# Rescue card (Audi TT): HMI does not boot

For a TT whose HMI no longer boots after the TT install, when GEM and M.I.B. are unreachable and
there is no shell on the unit. This card removes `carplay_hook_mhi2_tt.jar` and puts the stock
`mm-ipod`, `btstack` and `dio_manager` back if the installer's wrappers are in place. It runs from the unit's software-update
(SWDL) path, which starts without the HMI.

It is the [MHI2Q rescue card](../rescue_MoreIncredibleBash/README.md) with the TT file names. The
MHI2Q card was confirmed on a car; this TT variant was not yet. The TT has no MMI screen, so the
SWDL menu should appear in the Virtual Cockpit.

## Prepare the SD card

1. Put the **M.I.B. 3.7.1** build ([release](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash/releases/tag/V3.7.1)) on a FAT32 SD card as usual.
2. Copy this folder's files over it, replacing the existing ones:
   - `Swdlautorun.txt` goes in the card root. It enables SWDL autorun.
   - `Launcher/stuff.sh` replaces M.I.B.'s. It is M.I.B.'s own script with three blocks added at
     the start: one deletes `carplay_hook_mhi2_tt.jar` from `/mnt/app/eso/hmi/lsd/jars`, the
     others move the stock `mm-ipod`, `btstack` and `dio_manager` back over the wrappers (each
     only when the wrapper is there and the stock binary was kept).

## Use

1. Battery off.
2. Insert the SD card.
3. Battery on.
4. Ignition on, or start the engine.
5. Leave it for a while. On the MHI2Q car the screen went splash → black → splash → black, and
   then a hard reset with the button combination was needed.
6. The red SWDL menu appears. Press **Continue**, then **Cancel**, and remove the SD card.
7. The HMI boots normally.

The capture library and the renderer stay in `/mnt/app/root/hooks`; without the wrapper and the
jar nothing loads them. Run the TT uninstall card afterwards to remove them.
