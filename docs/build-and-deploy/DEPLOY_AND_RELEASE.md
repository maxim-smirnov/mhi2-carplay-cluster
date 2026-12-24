# Deploy and Release

## 📦 Build and package

Run `scripts/prepare_install.sh` from the repository root to build the unified release archives (USB + Wireless CarPlay, cluster renderers, APAC audio, UpMix and MMI controls). Pass `--no-build` to re-verify and repack existing build outputs without recompiling. Each run stages `build/release/{install,uninstall,logging}/mod/` and writes three flat ZIP archives with `mod/` directly at the ZIP root. [Packaging script](../../scripts/prepare_install.sh)

| Archive | Staged folder | Operation |
| --- | --- | --- |
| `build/install_<stamp>.zip` | `build/release/install/mod/` | Install or update CarPlay |
| `build/uninstall_<stamp>.zip` | `build/release/uninstall/mod/` | Restore stock backups and remove project files |
| `build/logging_<stamp>.zip` | `build/release/logging/mod/` | Collect logs and enable verbose logging |

### The artifact map

| Card location under `mod/carplay/` | Contents and destination |
| --- | --- |
| `root/mnt/app/root/hooks/` | Hook, renderers, atlas, `carplay.env`, static startup scripts, APAC library and SCENE model. |
| `root/mnt/app/eso/hmi/lsd/jars/` | Regional Java archives. The installer selects the variant for the unit. |
| `root/mnt/app/eso/hmi/lsd/images/` | Static MMI UI image assets (`carplay_badge_20.png`, `carplay_badge_51.png`, `carplay_dolby_atmos.png`). |
| `manifest.txt`, `build_info.txt` | Raw-copy file list and package identity, including commit, build date and audio/wireless selection. |
| `binpatch.py` | Patches the unit’s own SI, BT stack, AirPlay receiver, audio driver (`deva` or `deva_512` + `acdb_512`), display manager and MCD where the respective checks pass. |
| `wifi_runtime.py`, `wifi/runtime/` | Wi-Fi patcher, code/state payloads and manifest. The patcher checks the resident driver and io-pkt. |
| `wireless/` | Wireless integration included in the release ZIP. The installer checks the unit’s firmware before activation. [Firmware compatibility](../wireless-carplay/README.md#firmware-compatibility) |
| `carplay_child.json`, `ncm/` | SI child definition and USB reconnect resources. |

### Firmware and model identities

The [stock patch catalog](../stock-patches/README.md) records reference firmware identities, expected binary changes and the checks each patcher performs. The packager verifies the Wi-Fi payload hashes. The installer preserves the first stock backup of files it patches. Reference binaries from a particular firmware are useful for reproducing a change on the host.

## 💾 The M.I.B. SD install

For the owner-facing steps and supported firmware list, use the
[root installation guide](../../README.md#installation).

> [!WARNING]
> Update the MMI to a supported firmware version **before** installing.
> Older or unsupported software can brick the unit or leave it stuck at the Audi logo.
> The installer does not update the MMI firmware.

The installer reads the E2P train before replacing any payload file. An unreadable train or a unit outside Audi MHI2Q stops installation. An unverified Audi train and a conflicting mod each produce a warning on first detection. A repeat run in the same power cycle can acknowledge that warning. Each binary patch still uses its own compatibility checks.

For 5.1 / 5.1.2 and UpMix, `gate_audio` writes a single `AUDIO_AMP_MODE` (`stock`, `internal`, `external`, or `external_512`) into `/mnt/app/root/hooks/carplay.env`: external amplifier coding + `deva` selects `external` (6ch 5.1); external coding + `/HBpersistence/SWDL/amp_512` (installed by [amp_upgrade_SWUP](../../amp_upgrade_SWUP/README.txt)) atomically stages and activates the paired `deva_512` + `acdb_512` patches and selects `external_512` (8ch 5.1.2 Dolby Atmos); internal coding selects `internal` (stereo music with 48 kHz nav / 24 kHz voice rate upgrades). [Amplifier support](../audio/ODIS_AMP_MAPPING.md#external-amplifier-support)

Extract `install_<stamp>.zip` and copy its `mod/` folder to the root of the M.I.B. card. The folder already contains `mod/carplay/`, its manifest, and the payloads listed above.

To install, run the M.I.B. custom-script entry with CarPlay disconnected. Its name depends on the M.I.B. build:

| M.I.B. build | GEM entry | Runs |
|---|---|---|
| Release zips, tags up to **V3.7.1** | **Advanced Settings → Run individual script** ("Place command.sh with script in /mod/ folder in M.I.B SD root") | `/mod/command.sh` via `esd/scripts/individual.sh` |
| `main` since `e531867` (2024-07-05, "More clear naming") | **Advanced Settings → Run Custom Script** ("Run /mod/custom.sh from m.i.b. SD") | `/mod/custom.sh` via `esd/scripts/custom.sh` |

Until 2026-09-24 the package shipped only `custom.sh`, so on a release-zip M.I.B. the entry printed "Nothing to do!" and nothing was installed. The package now also ships `mod/command.sh`, a three-line forwarder to `custom.sh` (a symlink is impossible: the SD card is FAT). The M.I.B. launcher also sources `/mod/command.sh` while it installs M.I.B. itself (`apps/launcher:114-117`); `$0` is then the launcher, so the forwarder does nothing. The install and uninstall folders carry the forwarder.

The installer runs on MMX, remounts the target filesystems, checks the payload list and firmware, then activates files by rename. It removes conflicting NavActiveIgnore jars, applies the stock component patches, records the audio capabilities and configures the SI child, NCM, firewall, DIO and language resources. A fresh wireless installation also requests clearing saved CarPlay and Bluetooth pairings by default, and both fresh installs and upgrades request enabling MMI Wi-Fi hotspot SSID visibility. [Installer](../../install_MoreIncredibleBash/mod/custom.sh)

After a successful install the script flushes persistence and waits 20 seconds by default. On QNX it then requests a clean IOC reboot. When automatic reboot is disabled or the IOC command is unavailable or fails, the console asks for a clean manual restart.

#### Wi-Fi defaults

Every wireless install and upgrade sets the MMI hotspot to **channel 1** and **15 dBm**. No card configuration file is required. Wired-only installs skip this step. The installer reads both ConMan integers (partition `0x3F57B91D`, keys `3` and `4`) and records the old and new settings in the install log. It writes only changed values with the native persistence writer and verifies each readback. If the tools or original values are unavailable, the installer warns and skips both writes. If a write fails or the readback differs, it attempts to restore the original values and reports the failure.

After a channel change, Wireless CarPlay waits for the new hotspot configuration before advertising the channel. Check `Channel` and `TxPowerLevel` in the logging package's `uaputl_cfg_redacted.txt` after reboot. The wireless startup script also requests 15 dBm when the access point resets. The radio may limit the applied power. Check the driver readback in `carplay_wireless.log`.

The saved hotspot settings survive uninstall. To restore your previous values after uninstalling, use **M.I.B. → Network configuration → WLAN channel**, save and reboot.

#### Checking the installation

Watch the install output for `dio_manager.json: all hook message IDs registered` (or `dio_manager.json IDs already registered`). A `WARN dio_manager.json …` layout-mismatch line means the file had an unexpected layout, was left as-is, and stops the installer before language patching and wireless preparation; fix the file using the [manual step](#-route-guidance-message-ids-in-dio_managerjson) (or re-run once aligned), or route guidance, telephony, AppLinks, and Destination Sharing will not work.

To check an install on the unit (the mod only becomes active after a reboot):

```bash
grep carplay_startup.sh /mnt/system/etc/eso/production/smartphone_integrator.json
grep '6030:6032' /mnt/system/etc/pf.conf /mnt/system/etc/pf.ecm0.conf
grep -c '"0x5204"' /mnt/system/etc/eso/production/dio_manager.json
grep -c '"0x4171"' /mnt/system/etc/eso/production/dio_manager.json
```

Both counts must be 1. The unit's `grep` has no working `-o`, so check a representative ID from each set. The full list is in the table below.

On a car with the LTE modem the live profile is `pf.ecm0.conf`, not `pf.conf`.

**Uninstall before updating MMI firmware.** The installer saves the E2P firmware train in `/mnt/app/root/.carplay-stock-train` before changing the payload. Both cards stop if a recorded train differs or cannot be read. They also compare the current Bluetooth stack, smartphone integrator and Wi-Fi driver with their backups, including on older installations without a train record. The older format cannot prove the original train. If the check fails, preserve the backups for recovery and verify the installed firmware. A second run does not override this check.

To uninstall, extract `uninstall_<stamp>.zip`, copy its `mod/` folder onto the card root, and run the same menu entry. The uninstaller moves each critical file’s adjacent `*.carplay-stock` backup back into place, including the Wi-Fi driver, then restores any remaining backups. If a critical restore fails, it preserves runtime files for a retry. [Uninstaller](../../uninstall_MoreIncredibleBash/mod/custom.sh)

### Collecting logs

Download `logging_*.zip` from **Assets** in the [latest release](https://github.com/luka-dev/mib2q-carplay-rgi/releases/latest). Extract the ZIP, copy its `mod/` folder to the root of the M.I.B. SD card and run it through the same menu entry used for installation.

```mermaid
flowchart LR
  accTitle: Two-run log collection with verbose
  accDescr: The first run saves the current logs into the next numbered folder and creates the verbose marker. After a phone reconnect and a CarPlay session, the second run saves the verbose session into the following folder.

  run_1["💾 Run 1: save NNN"] --> marker["/tmp/carplay_verbose created"]
  marker --> reconnect["📱 Reconnect phone, use CarPlay"]
  reconnect --> run_2["💾 Run 2: save NNN+1 with verbose logs"]

  classDef primary fill:#dbeafe,stroke:#2563eb,stroke-width:2px,color:#1e3a5f
  classDef success fill:#dcfce7,stroke:#16a34a,stroke-width:2px,color:#14532d
  class run_1,run_2 success
  class marker,reconnect primary
```

- **Where:** `<card>/carplay_logs/NNN/`, where `NNN` is the highest existing number + 1, so a deleted older folder is never reused. The unit clock is often wrong, so `info.txt` records what it said and whether verbose was already on. A read-only card is remounted writable (`mount -uw`, trying `sda0`, `sdb0`, `usb0_0`).
- **What:**

| In the folder | Content |
|---|---|
| `tmp/` | `/tmp/*.log*`, `carplay_*`, `spatial_*`, `*.pid`; never the shared-memory objects that also live in `/tmp` |
| `config/` | `dio_manager.json`, `smartphone_integrator.json`, `pf.conf`, `pf.ecm0.conf` |
| `core/` | cores of `dio_manager`, both renderers and `smartphone_integrator` from `/mnt/ota/system/core` |
| `*.txt` | `sloginfo` of MMX and RCC, `pidin ar` / `info`, `mount`, `df`, `ifconfig`, `netstat -rn`, `pfctl -sr`, the hook and jar listing, every `*.carplay-stock`, the `/tmp` and core listings |

- **Verbose:** the run ends by creating `/tmp/carplay_verbose` ([what it switches on](BUILD_SYSTEM.md)). The hook and the Java log read it at the next phone connect, `altscreen_render` at its next report. The marker is in RAM, so a reboot turns verbose off again.
- **Check:** `scripts/test_logging_mib.sh` runs it on a fake card under every shell found (ksh93, mksh from the pdksh line like QNX 6.5 `/bin/sh`, dash, sh).

## 🔧 Manual install (without M.I.B.)

For a bench install from an authorized MMX shell, use the complete prepared install folder and its `mod/custom.sh`. Keep `mod/carplay/` beside the script so the same firmware checks, regional JAR selection, per-unit binary patching and rollback procedures apply. Set `CARPLAY_AUTO_REBOOT=0` for a session where the operator will restart the unit separately. Coordinate activation with the vehicle operator.

## 🧭 Route-guidance message IDs in dio_manager.json

Route guidance needs **two** things, and the installer provides only one:

1. **The hook's Identify patch** (automatic). `rgd_identify_patcher` adds or replaces the route-guidance component `0x001E` in the outgoing iAP2 Identify, so iOS offers route guidance at all (`hook/routeguidance/rgd_hook.c:1547-1611`). It does not touch any message-ID list.
2. **The message-ID registration** (done by `custom.sh`, or by hand as below). The Cinemo iAP2 SDK inside `dio_manager` only passes messages listed in `/mnt/system/etc/eso/production/dio_manager.json`. Without the IDs, iOS sends route guidance and the SDK drops it; iOS also never sends lane guidance (`0x5204`) unless it is in the received list. **[car]** (early development; recorded in the original deployment guide)

Stock MU1316 P5087 lists none of them (checked against the firmware copy of `dio_manager.json`, lines 164 and 177). Add:

| List | IDs to add | Messages |
|---|---|---|
| `MessagesSentByAccessory` | `0x5200`, `0x5203` | StartRouteGuidanceUpdates, StopRouteGuidanceUpdates |
| `MessagesReceivedFromDevice` | `0x5201`, `0x5202`, `0x5204` | RouteGuidanceUpdate, RouteGuidanceManeuverUpdate, LaneGuidanceInformation |
| `MessagesSentByAccessory` | `0x415B`, `0x415C`, `0x415D`, `0x415F`, `0x4160`, `0x4170` | AcceptCall, EndCall, SwapCalls, HoldStatusUpdate, MuteStatusUpdate, StartListUpdates ([CarPlay Telephony](../cluster-and-rgi/CARPLAY_TELEPHONY.md)) |
| `MessagesReceivedFromDevice` | `0x4171` | ListUpdate (recents and favorites) |
| `MessagesSentByAccessory` | `0xA101` | VehicleStatusUpdate ([Vehicle Data To Phone](../connect-and-usb/VEHICLE_DATA_TO_PHONE.md)) |
| `MessagesReceivedFromDevice` | `0xA100`, `0xA102` | Start/StopVehicleStatusUpdates |
| `MessagesSentByAccessory` | `0xAD00`, `0xAD02`, `0xAD03` | AppLinks discovery (`StartAppLinks`, `StopAppLinks`, `RequestAppLinkIcon`) |
| `MessagesReceivedFromDevice` | `0xAD01`, `0xAD04` | AppLinks catalog updates and icon transfer setup |
| `MessagesSentByAccessory` | `0x10DA`, `0x10DC`, `0x10DD` | Start/StopDestinationSharingUpdates, DestinationInformationStatus ([Destination Sharing](../cluster-and-rgi/DESTINATION_SHARING.md)) |
| `MessagesReceivedFromDevice` | `0x10DB` | DestinationInformation (Apple Maps "Share with Audi") |
| `"nmea"` | bit `0x08` ORed in (`0x0003` → `0x000B`) | PASCD / VehicleSpeedData advertised; the hook sends the sentences |

Without the telephony IDs the call screen still works (it comes from stock `DSICarplay`); only the cluster's recents/favorites lists, hold/resume and mic mute are missing. If iOS rejects the telephony IDs in Identify, Cinemo removes them from its identification pool by itself and continues (`OnIdentificationRejected`, `libNmeVfs.so@0xE438C`). **[decompile]**

The file is not strict JSON: it carries `##` comment lines above each list, so edit the two list lines as text and do not run it through a JSON tool.

**Installer.** `patch_dio()` in `custom.sh` (`install_MoreIncredibleBash/mod/custom.sh:114-157`) does this in plain ksh, like the PF edit. It reads the file line by line, appends each missing ID before the list's closing `]`, and leaves `##` lines alone. It refuses to write unless it found exactly one of each list and every ID in `DIO_SENT_IDS` / `DIO_RECV_IDS` is present afterwards. It backs up the stock file once as `dio_manager.json.carplay-stock` (so both uninstall paths restore it), then swaps the file in with an atomic rename. Re-running it is a no-op. `scripts/test_install_dio.sh` checks all of that under ksh, dash and sh. **[code]**

**By hand (manual installs).** If you install without the M.I.B. script, or the installer printed a `WARN`, do the same over SSH after the files are in place and **before** the reboot (`dio_manager` reads the file only at start). On the host, in a `#!/bin/bash` script, with `HU` set to your unit's SSH target:

```bash
F=/mnt/system/etc/eso/production/dio_manager.json

# 1. Make /mnt/system writable and keep a stock backup once.
#    The uninstaller renames every *.carplay-stock back, so this also covers removal.
ssh -n "$HU" "mount -uw /mnt/system; [ -e $F.carplay-stock ] || cp -p $F $F.carplay-stock"

# 2. Pull the file and add the IDs on the host. Re-running is a no-op.
ssh -n "$HU" "cat $F" > dio_manager.json
python3 - dio_manager.json <<'PY'
import re, sys
path = sys.argv[1]
text = open(path).read()
add = {"MessagesSentByAccessory": ["0x5200", "0x5203", "0x415B", "0x415C", "0x415D", "0x415F", "0x4160", "0x4170", "0xA101", "0xAD00", "0xAD02", "0xAD03", "0x10DA", "0x10DC", "0x10DD"],
       "MessagesReceivedFromDevice": ["0x5201", "0x5202", "0x5204", "0x4171", "0xA100", "0xA102", "0xAD01", "0xAD04", "0x10DB"]}
for key, ids in add.items():
    m = re.search(r'"%s"\s*:\s*\[([^\]]*)\]' % key, text)
    have = [h.upper() for h in re.findall(r'"(0x[0-9A-Fa-f]+)"', m.group(1))]
    new = [i for i in ids if i.upper() not in have]
    if new:
        text = text[:m.end(1)] + "".join(', "%s"' % i for i in new) + text[m.end(1):]
# NMEA bitmask: add PASCD (0x08) so dio advertises VehicleSpeedData.
text = re.sub(r'"nmea":"(0x[0-9A-Fa-f]+)"', lambda m: '"nmea":"0x%04X"' % (int(m.group(1), 16) | 8), text)
open(path, "w").write(text)
PY

# 3. Push it back atomically (the unit has no scp), then flush to flash.
ssh "$HU" "cat > $F.new" < dio_manager.json
ssh -n "$HU" "chmod 644 $F.new && mv $F.new $F && sync"

# 4. Verify on the host copy: every ID must be listed.
grep -oE '"0x(520[0-4]|415[BCDF]|4160|417[01]|A10[0-2]|AD0[0-4]|10D[A-D])"' dio_manager.json | sort -u
```

Then disconnect CarPlay and have the owner reboot the HU (never reboot it unasked, see below). After the reboot, start a route in Apple Maps: the cluster must show the turn card and the HUD arrow. If nothing appears, check the file again with the grep above: when the IDs are missing the SDK drops the messages before the hook sees them, so the hook logs nothing about them. (The hook's WARN `Unknown 0x52xx msgid=…`, `hook/framework/hook_framework.c:360-368`, covers only IDs that do arrive but that the hook does not handle.)

To undo only this step: `ssh -n "$HU" "mount -uw /mnt/system; mv $F.carplay-stock $F; sync"`, then reboot.

The runtime side of the install (which process owns what, the generation monitor, why renderers are never `servicemgr` services) is in [Architecture](../reference/ARCHITECTURE.md).

## 🌐 SSH deploy and its traps

No SSH deploy script remains in `scripts/`. A push over SSH is done by hand; the development unit answers at `root@10.173.189.1` (or other `10.173.189.x` addresses), which is that unit's own setup, not a stock address. The unit has a bare QNX environment, and a naive copy fails in four ways:

| Trap | Fix |
|---|---|
| The unit has no remote `scp` binary | Push with `ssh host 'cat > /path/file.new' < local`, then `chmod`, `mv` and `sync`. |
| sshd rate-limits repeated password logins | Open one multiplexed master (`ControlMaster=auto`, with a `ControlPath` under 104 bytes) and reuse it. The first call goes through `sshpass`; the rest are plain `ssh`. |
| `ssh` inside `while read` eats the loop's stdin | Always use `ssh -n` (or `< /dev/null`) in loops. |
| zsh does not word-split unquoted `$OPTS` | Put deploy snippets in a `#!/bin/bash` script, not inline. |

The login banner prints on STDOUT even for `ssh host cmd`, so a binary read-back has to print a marker first (`echo __BEGIN__; cat f`) and strip everything up to it. The unit has no `scp`, `tar`, `cksum`, `sha256sum` or `base64`, so the only end-to-end check is to read the file back and `cmp` it locally. `/mnt/app` stays read-only until `mount -uw /mnt/app`. `/tmp` maps to `/dev/shmem`, which cannot hold directories. Source: `memory/audi_ssh_transport_traps.md`.

## ⚠️ Never reboot the unit unasked

This is a hard rule, not a preference: the user is usually sitting in the car.

- **Deploying files is fine; restarting is not.** Copy the artifacts, report what is staged, and say plainly that it needs a restart to take effect. Then **stop and wait**. Approval to deploy is not approval to reboot, and approval once is not approval the next time. See `memory/feedback_never_reboot_unit.md`.
- **The C hook** (`libcarplay_hook.so`) is loaded per fork. `carplay_startup.sh` adds `LD_PRELOAD` only to its own `dio_manager` (`deploy/smartphone_integrator/carplay_startup.sh:50`), so a new `dio_manager` generation picks up a redeployed `.so`.
- **The jar is different.** `carplay_hook.jar` is on j9's `-Xbootclasspath`, so it does nothing until the JVM restarts. Killing j9 counts as a critical-process death and **restarts the whole system** (about 50 s): SSH drops and the screen goes black mid-drive. Always warn before killing j9. See `memory/java_jar_deploy_reboots_unit.md` and [Landmines](../LANDMINES.md).

The install is atomic per file (a rename on the same partition), not a transaction across both flash partitions. The next clean restart activates the release.

Provenance: `install_MoreIncredibleBash/mod/custom.sh`, `uninstall_MoreIncredibleBash/mod/custom.sh`, `deploy/smartphone_integrator/README.md`, `deploy/pf/README.md`.

History: the pre-TCP releases installed the hook by adding `LD_PRELOAD` directly to the SI JSON and the jar by prepending it to `CLASSPATH` in `navigation.json`, plus a patched `komoviewstyle.conf`; see [Archive and History](../reference/archive/ARCHIVE_AND_HISTORY.md).

**Related:** [Upmix Listening and Deploy Log](../audio/archive/UPMIX_LISTENING_AND_DEPLOY_LOG.md) — the upmix deploy chronology and its SSH notes.


---

## 📚 Sources

Merged originals were removed from the tree after this note absorbed them; they remain in git history (commit 23972aa).

- `RELEASE_ARTIFACTS`: the source → on-unit map, SD layout and firmware/model hashes.
- `DEPLOYMENT`: install/uninstall steps and process ownership.
- `oldREADME`: the pre-TCP device paths.

## Audi TT installation

The TT card installs `carplay_hook_mhi2_tt.jar`, the iAP2 capture
(`libcarplay_iap2_capture.so`), the maneuver renderer (`maneuver_render`) with the
touchpad cursor, and the [first parts of wireless CarPlay](#audi-tt-wireless-carplay).
Build them and write the card:

```sh
JXE2JAR=/path/to/jxe2jar QNX_TOOLCHAIN_VARIANT=8.5 ./scripts/prepare_mhi2_tt_install.sh
```

This (or `make tt`) writes `build/card_mhi2_tt/`, one card for everything. Copy its contents
over a M.I.B. card, 3.7.1 or newer. What a run does depends on the unit:

- **First run**, or a card with another version: copies every stock file it will change to
  `<card>/backup/` (without that copy it does not install), saves the stock state to `<card>/tt_logs/`,
  installs, and turns on full logs (`carplay_verbose`).
- **Later runs**: save logs to the next `<card>/tt_logs/NNN/` and print a summary.
- `uninstall` instead of `auto` in `mod/action.txt`: saves the logs, then removes everything.
- The `rescue` folder has the files for a unit whose HMI does not boot. They do nothing there;
  copy them to the card's root only when needed.

The installed version is kept in `/mnt/persist/carplay_tt/installed`.

Two M.I.B. functions can undo a part of the install: its SSH installer writes the firewall files
again from its own copy, and its `NavActiveIgnore.jar` replaces a class this build relies on. The
next run of the card notices both and installs again. M.I.B.'s CarPlay Maps (since 3.8.0) is for
VW, Skoda and SEAT and refuses the TT's firmware.

What an install changes, and where the original is:

| Stock file | Kept on the unit | On the card |
|---|---|---|
| `/mnt/app/armle/usr/sbin/mm-ipod` | `mm-ipod.orig` next to it | `backup/mm-ipod` |
| `/mnt/app/eso/bin/apps/btstack`, `dio_manager` | `/mnt/app/root/hooks/wireless/stock/` | `backup/` |
| `/mnt/system/etc/pf*.conf` | five added lines with a mark, the rest is as it was | `backup/` |
| the HMI's `lsd.jxe` | not changed, the jar is loaded before it | |

If the unit's own copy of a program is missing, the card's uninstall takes it from `backup/`.
The uninstall also deletes `/mnt/persist/carplay_tt` and `/mnt/persist/carplay` (switches, the
wireless pairing). The options from the settings page stay in the HMI's own settings storage;
without the jar nothing reads them.

The same parts also come as separate cards, `build/install_mhi2_tt/mod/`,
`build/uninstall_mhi2_tt/mod/` and `build/tools_mhi2_tt/mod/`, each with a zip next to it. `SKIP_BUILD=1` reuses what `build/` holds; `NO_CAPTURE=1`,
`NO_RENDERER=1` or `NO_WIRELESS=1` leaves that part off the card. The install card carries a
`VERSION` (printed by the installer) and `SHA256SUMS`.

### Install

Unplug the phone. Run
**GEM → M.I.B. → Advanced Settings → Run Custom Script** (or **Run individual
script** on older M.I.B. versions), read the log on screen, and restart the
unit fully. Before changing anything the installer:

- reads the platform train from E2P, or from the RCC's
  `/mnt/efs-persist/SWDL/CachedTrain.txt` when E2P gives nothing, and accepts
  only MHI2 AU43x;
- lists every `*.jar` and `*.zip` under `/mnt/app/eso/hmi/lsd/jars/`, which
  `lsd.sh` all puts on the HMI classpath, and stops on one that is neither stock
  MU1339 nor known: another mod may replace the same stock classes. If you know
  they are harmless, put an empty `IGNORE_CONFLICTS` file in `mod/carplay/` (or
  run with `IGNORE_CONFLICTS=1`);
- checks that `/mnt/app/armle/usr/sbin/mm-ipod` is the stock binary or this
  card's wrapper. On anything else, or a stock binary with an `mm-ipod.orig`
  already next to it, it stops.

It then renames the MHI2Q jars of this project and M.I.B.'s NavActiveIgnore to
`*.carplay-off` (lsd.sh does not load those) and activates the TT jar; if that
fails, the renamed jars are switched back on. Then the native parts that are on
the card; one that is not on the card is removed from the unit:

- `/mnt/app/root/hooks/libcarplay_iap2_capture.so`, and
  `/mnt/app/root/hooks/iap2-rgi.cfg`: the stock `/etc/mm/iap2.cfg` plus an
  `[ident]` section with receive IDs `0x5201,0x5202,0x5204` and send IDs
  `0x5200,0x5203`. `iap2-dest.cfg` does the same for destination sharing
  (receive `0x10DB`, send `0x10DA,0x10DC,0x10DD`), `iap2-rgi-dest.cfg` for both.
  The `-vehicle` copies add vehicle data (receive `0xA100,0xA102`, send `0xA101`) and
  `PASCD` in the `[location]` sentence list, alone or with the other two.
  If the stock file already has `[ident]`, it writes none and all requests stay
  off;
- `/mnt/app/root/hooks/maneuver_render` and `flag_atlas.rgba`;
- the stock binary kept as `mm-ipod.orig` and `mod/mm-ipod-wrapper.sh` in its
  place. If the wrapper cannot be put in place, the stock binary stays.

With no native part on the card the stock `mm-ipod` comes back.

### At run time

`usblauncher` starts `mm-ipod` on every phone plug. The wrapper starts the
renderer once (it then keeps running; the pid is in
`/tmp/carplay_maneuver_render.pid`) with its own environment: no capture
variables and the `startup.sh` library path, since `libGLESv2` loads NVIDIA's
shader compiler from `/mnt/app/root/lib-target`. Then it runs `mm-ipod.orig`
with the same arguments, the library in `LD_PRELOAD` and
`MHI2_MM_IPOD_CAPTURE=1`. `DisplayManagerMIB2High` arms the tile layer at HMI
start when `maneuver_render` is installed, so the tile needs the restart after
the install.

The optional features are off after an install. **CarPlay settings** switches them:
Telephone, Options, Connection manager, then Options again. It takes the place of the
stock "About CarPlay" page. Each switch is an empty file in `/mnt/persist/carplay_tt`,
the unit's persistent storage, so the wrapper can read it before the HMI is up. An
install keeps them, an uninstall removes them:

| Row | File | Effect |
|---|---|---|
| Route guidance | `carplay_tt_rgi` | also request route guidance: `MHI2_RGI_SUBSCRIBE=1`, `MHI2_IAP2_DEVICE=/dev/ipod0` and `config=` pointed at `iap2-rgi.cfg` |
| Share with Audi | `carplay_tt_dest` | offer "Share with Audi" in Apple Maps, see below: `MHI2_DEST_SHARE=1` and `config=` pointed at `iap2-dest.cfg`, or `iap2-rgi-dest.cfg` together with route guidance |
| Car data to iPhone | `carplay_tt_vehicle` | also send vehicle data to the phone, see below: `MHI2_VEHICLE_DATA=1` and `config=` pointed at the matching `iap2-*vehicle.cfg` |
| Engine | `carplay_tt_diesel` | with car data: tell the phone the car is a diesel; without the file, petrol |
| CarPlay keys | `carplay_tt_keys` | console key shortcuts while CarPlay is connected, see below; works at once |
| Touchpad cursor | `carplay_tt_cursor` | the touchpad moves a cursor over CarPlay, see below: starts `touch_cursor` |
| Album art | `carplay_tt_cover` | the cover of the CarPlay song on the media tab, if cover art is coded: `MHI2_COVER_ART=1` and `MHI2_IAP2_DEVICE=/dev/ipod0` ([how it works](../altscreen-and-video/COVER_ART_PIPELINE.md#audi-tt)) |
| CarPlay calls | `carplay_tt_calls` | CarPlay calls in the Virtual Cockpit: `MHI2_CALLS=1` and `MHI2_IAP2_DEVICE=/dev/ipod0` ([how it works](../cluster-and-rgi/CARPLAY_TELEPHONY.md#audi-tt)) |
| Siri key | `carplay_tt_siri` | a short press of the voice key opens Siri while CarPlay is connected; works at once ([how it works](../connect-and-usb/VEHICLE_DATA_TO_PHONE.md#audi-tt-siri-key)) |
| Wireless CarPlay (test) | `carplay_tt_wireless` | wireless CarPlay, [see below](#audi-tt-wireless-carplay). Applies after a restart |

The CarPlay keys and the Siri key work at once, wireless CarPlay after a restart, the others from the next phone plug on. The marker files for testing stay in
`/mnt/app` and have no row. They are read from the next phone plug on too
(`carplay_tt_nokdk` at HMI start):

| Marker | Effect |
|---|---|
| `/mnt/app/carplay_tt_nocapture` | run the stock `mm-ipod` as it is |
| `/mnt/app/carplay_tt_norender` | do not start the renderer or the cursor |
| `/mnt/app/carplay_tt_nokdk` | leave the stock maneuver tile alone (no tile layer) |
| `/mnt/app/carplay_tt_norgi` | while requesting, send stop on the next timer tick; remove it to request again |

The tools card switches both kinds by name.

With `carplay_tt_keys`, a short press of NAV opens CarPlay Maps, MEDIA opens Now
Playing and TEL opens Phone. Hold the key for its Audi function: 0.6 s for MEDIA,
about 1.1 s for NAV and TEL, whose press the HMI delays by 0.5 s because they also
start the service key combinations. RADIO and MENU stay stock until you choose a screen for them;
BACK always does.

The page also has options for these features: turn preview and its timing, what to show
after a shared place, a screen for each key, the hold rule and the cursor speed. They work at once.
They are values in the HMI's own storage (namespace 1009), as on the MHI2Q, not files, so the tools
card does not show them and an uninstall leaves them there, unused.

With `carplay_tt_cursor`, sliding a finger on the touchpad moves a ring over CarPlay and
pressing the knob taps under it. Two fingers drag, turning the knob hides the ring.
Pinch is not available. The switch off, the ring's window missing or a touchpad other
than 1024 x 1024 leaves the touchpad a D-pad
([how it works](../reference/MMI_TOUCH_CURSOR.md#audi-tt)).

With `carplay_tt_dest`, the unit introduces itself to the iPhone as "Audi" for
Apple Maps' share menu ([how it works](../cluster-and-rgi/DESTINATION_SHARING.md)).
What a shared place does depends on the coding:

- with the emergency call module (car functions 50 and 51), Audi's own
  confirmation popup asks before navigation starts;
- without it that popup does not exist. The Audi map opens at the place instead,
  or waits there with "Stay in CarPlay";
  press the knob for "Destination details" and "Start route guidance".

With `carplay_tt_vehicle`, the phone gets the wheel speed about once a second, and the
range, outside temperature and low-fuel warning when they change
([how it works](../connect-and-usb/VEHICLE_DATA_TO_PHONE.md)). Each goes out only after
the phone asks for it. Audi's own low-fuel popup still appears during CarPlay guidance:
the filter for it covers the MMI popup manager, not the one in the TT's cockpit.

Requests are off by default; passive capture comes first on the car. The CarLife
config is never changed. Requests go through `/dev/ipod0`, `mm-ipod`'s default node
for the first device (`/dev/ipod#`). `mm-ipod` opens its own node there, so with
requests on, the library adds `_RESMGR_FLAG_SELF` when the node is attached; the node
is a directory and only opens read-only.

The stock driver answers a message ID it does not know, such as route guidance and
destination messages, with an error and never frees its receive buffer. After about
ten of them it stops receiving. The capture changes that one result in memory, so the
message reaches the capture point and the buffer is reused.

Logs: `/tmp/carplay_mm_ipod.log` for the capture, `/tmp/carplay_wireless_phone.log` for it in the
wireless receiver (the common `carplay_verbose`
marker enables INFO) and `/tmp/maneuver_render.log` for the renderer, with the
previous run in `.log.1`. Missing message IDs, insufficient Identify capacity or
an unmatched Identify table leave requests off. The hook waits for both
authentication and Identify acceptance before requesting updates. Sends run one
at a time on their own thread; a stalled request is logged after two seconds and
further requests wait for it while capture continues. Shutdown sends no
messages.

### Audi TT: wireless CarPlay

Wireless CarPlay on the TT does what CarPlay over the cable does. The iPhone finds the car
over Bluetooth as a CarPlay car, the daemon identifies it, answers the authentication challenge with
the unit's own chip (`/dev/i2c8`) and hands over the hotspot name, password and channel. The iPhone
then connects over the hotspot to a second copy of the unit's own CarPlay receiver, `dio_manager`.

`libcarplay_receiver.so` is loaded into that copy. When the daemon asks for the receiver, `TtWireless`
in the HMI adds the iPhone to the Smartphone Integrator's list of phones, which only knows the cable.
The HMI then offers CarPlay as it does for a cable, and its start command opens the receiver with the
right screen and controls. The first time, the iPhone waits until you have accepted CarPlay on the
MMI. The receiver ends after every session, as it does with a cable, and `wireless-start.sh` starts
it again.

Music comes as AAC, which nothing on the TT can decode, so the library brings FAAD2 for it. It feeds
the receiver's own buffer ([audio_stream.c](../../hook/wireless/audio_stream.c)), and the unit plays
it on the same output as over the cable. The iPhone is offered what the receiver takes there: 48 kHz
stereo for music and 16 kHz for voice.

Voice comes as Opus and plays on the unit's own outputs: `ANN4` for Siri, `TEL2` for calls and
`ANN3` for navigation prompts, which play over the music. Siri and calls send the car's microphone
(`MIC2`) back. The receiver always reads it at 48 kHz and keeps every third sample, so 16 kHz is the
only voice rate that works.

On a cable, `mm-ipod` reads the phone's messages: song, calls, network, route guidance and so on.
Over Wi-Fi the daemon has them and passes them to the receiver, where
[phone_link.c](../../hook/mhi2/phone_link.c) hands them on two ways:

- [phone_status.c](../../hook/mhi2/phone_status.c) writes the files in `/ramdisk/pps/iap2` that
  `mm-ipod` writes on a cable. `dio_manager` reads them and gives song, call and network to the HMI.
  It only reads them while it is connected to the driver, so `phone_link.c` also stands in for the
  driver's client library (`iap2_connect`), and passes the car's position on to a phone that asks.
- `libcarplay_iap2_capture.so`, the library for `mm-ipod`, is loaded into the receiver. Route
  guidance, **Share with Audi**, car data, calls and album art run the same code as on a cable.
  Their messages go back to the phone through the daemon.

The switches are the same, and `wireless-start.sh` also tells the daemon to offer the iPhone only
what is switched on. A change applies after the running CarPlay session. The iPhone starts over
Bluetooth and moves its messages into the CarPlay session once that is up; then Bluetooth can go.

Each phone has its own row in the MMI's list, with the name it gave itself, and the MMI remembers
per phone whether CarPlay was accepted. A phone you disconnect there stays in the list while it is
near; pick it to connect again. The daemon looks for the phones that had CarPlay before, the last
one first, but not for one you disconnected in the MMI, which remembers that choice as well: it does
not come back by itself until you pick it. Deleting a phone in the MMI removes it from the search.
Only one wireless phone is in the list at a time, and a second one waits until the first has left.

The cable has priority: plugging in an iPhone ends wireless CarPlay, and it comes back when the
cable is out. The MMI turns down a phone that appears while it still ends CarPlay with another, so
`TtWireless` shows the new one only after that, at most 10 seconds later.

It needs M.I.B.'s MicroPython on the card (`apps/sbin/beta/micropython`), so copy `mod/` onto the
M.I.B. card for it. The installer patches a copy of the unit's own `btstack` and checks every
address it uses against the code first; it reads the unit's `libairplay.so` the same way for the
receiver. Without MicroPython, or on files that do not match, it leaves wireless CarPlay out and
Bluetooth and `dio_manager` as they were. The unit's firewall gets five rules, marked
`# carplay-tt`, that let phones on the hotspot reach the receiver.

| File | |
|---|---|
| `/mnt/app/eso/bin/apps/btstack` | `mod/btstack-wrapper.sh`, started by `connectivity_launcher` |
| `/mnt/app/root/hooks/wireless/stock/btstack` | the stock binary; the uninstall moves it back |
| `/mnt/app/root/hooks/wireless/btstack` | the patched copy ([how it works](../wireless-carplay/BTSTACK_GRAFT.md)) |
| `/mnt/app/root/hooks/wireless/wireless-daemon` | the iAP2 daemon, as on the MHI2Q ([how it works](../wireless-carplay/IAP2_DAEMON.md)) |
| `/mnt/app/eso/bin/apps/dio_manager` | `mod/dio-wrapper.sh`: the cable stops the wireless copy, then the stock binary runs |
| `/mnt/app/root/hooks/wireless/stock/dio_manager` | the stock binary, for both; the uninstall moves it back |
| `/mnt/app/root/hooks/wireless/libcarplay_receiver.so` | loaded into the wireless copy only |
| `/mnt/app/root/hooks/airplay210.profile` | the addresses of the unit's own `libairplay.so`, written by the installer |
| `/mnt/system/etc/pf*.conf` | the five firewall rules; the uninstall takes them out |
| `/mnt/persist/carplay_tt/wireless_policy.conf` | the phones the daemon looks for, written by `TtWireless` |
| `/mnt/persist/carplay_tt/wireless_peer_names.conf` | their names, written by the daemon |
| `/mnt/app/root/hooks/wireless/wireless_autoconf` | reads the hotspot settings into `/mnt/persist/carplay_tt/wireless.env` (mode 0600) |

With the switch off the wrapper runs the stock binary and nothing else. With it on, it runs the
patched one and starts `wireless-start.sh`, which waits for the hotspot and keeps the daemon and the
receiver running. A receiver that fails three times in a row is left off until the next restart.
If `btstack` has to start a fourth time since boot, the wrapper goes back to the stock
binary until the next restart, so a crash cannot leave the car without Bluetooth.

The TT's `dio_manager.json` has no display name for the car, so `wireless-start.sh` gives the
daemon one with the name, manufacturer and version from `/etc/mm/iap2.cfg`, the same as over USB.

The MMI's Wi-Fi hotspot has to be on, with a password set in the MMI at least once. A
factory-fresh unit in the emulator has none stored, and the log then says `incomplete or
invalid AP persistence records`. The transmit power stays as it is; the daemon does add
Apple's information element to the hotspot's beacon. Logs: `/tmp/carplay_wireless.log` and
`/tmp/carplay_autoconf.log`, and `/tmp/carplay_hook.log` for the receiver; the tools card copies all three.

### Uninstall and recovery

Copy `build/uninstall_mhi2_tt/mod/` to the card and run it the same way. It puts
the stock `mm-ipod` back from `mm-ipod.orig` and the stock `btstack` and `dio_manager` from
`/mnt/app/root/hooks/wireless/stock/`, removes the jar, the capture files,
the renderer, the wireless files and the firewall rules, and renames the `*.carplay-off` jars back; a full restart
unloads the jar.

If CarPlay does not start after the install, `touch
/mnt/app/carplay_tt_nocapture` and replug the phone, or restore the binary by
hand:

```sh
mount -uw /mnt/app
cp /mnt/app/armle/usr/sbin/mm-ipod.orig /mnt/app/armle/usr/sbin/mm-ipod
```

If Bluetooth misbehaves with **Wireless CarPlay (test)** on, switch it off (the tools card can
too: `-carplay_tt_wireless`) and restart: the stock `btstack` runs again.

If the HMI does not come up, delete
`/mnt/app/eso/hmi/lsd/jars/carplay_hook_mhi2_tt.jar` over telnet and restart, or
use the rescue card below.

### Without a shell on the unit

Everything above can be done with cards from M.I.B. alone, without an
Ethernet adapter:

- **Tools card** (`build/tools_mhi2_tt/mod/`, written by the package script).
  Each run switches the marker files listed in `mod/markers.txt` (`+name` to
  create, `-name` to remove; only the switches and markers in the tables above and
  `carplay_verbose`), saves the train, file listings, `pidin ar`, `sloginfo` and
  the CarPlay logs to `<card>/tt_logs/NNN/`, and prints a summary: what is
  installed, which markers are on, what runs, and the key line of each log.
- **Uninstall card** to take everything off again.
- **Rescue card** ([`rescue_MoreIncredibleBash_mhi2_tt/`](../../rescue_MoreIncredibleBash_mhi2_tt/README.md))
  if the HMI no longer boots, so GEM and M.I.B. are gone: it runs from the
  software-update path, removes the TT jar and puts the stock `mm-ipod` back.
  Not yet tried on a TT.

### Config helper

`scripts/prepare_mhi2_iap2_config.py` writes the same route-guidance config on
the host, preserving existing sections and message IDs, for an `iap2.cfg` that
already has an `[ident]` section:

```sh
python3 scripts/prepare_mhi2_iap2_config.py /path/to/iap2.cfg build/iap2-rgi.cfg
```

It refuses ambiguous input or an existing output. The driver's 64-ID limit
includes built-in IDs; the helper can bound custom IDs only.

Still to check on the car: the wrapper starts from `usblauncher`, the hook
loads into `mm-ipod`, the displaymanager composes window "98" over the tile,
shader compilation, Identify acceptance, route/maneuver/lane traffic,
stop/resume, phone reconnect, the shared destination and its popup.
