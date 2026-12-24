CarPlay for the Audi TT - one SD card

1. Put M.I.B. 3.7.1 on a FAT32 card, then copy everything from this folder over it.
2. In the car, phone unplugged: GEM, M.I.B., Advanced Settings, Run individual script.
   It installs. Restart the unit.
3. Turn features on in the car: Telephone, Options, Connection manager, Options,
   CarPlay settings. Replug the phone after a change. Wireless CarPlay needs a restart.
4. Run the same script again whenever you want the logs saved to tt_logs/ on the card.
   If something went wrong, do it before a restart: a restart deletes the logs.

Remove everything: write uninstall instead of auto in mod/action.txt, run, restart.

The screens stay black and M.I.B. cannot be reached: on a computer copy the two items inside
the rescue folder to the root of this card, replacing Launcher/stuff.sh, and follow
rescue/README.md.
