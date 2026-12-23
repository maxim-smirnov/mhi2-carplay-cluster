# Audi TT delta for the Java patch

`java_patch/` is written for the MHI2Q. The Audi TT 8S (MHI2, MU1339) has other stock classes, one screen (the Virtual Cockpit) and no map on the cluster. This folder holds everything that differs. `scripts/build_java.sh` copies `java_patch/`, deletes the files in `remove.txt`, copies `src/` over it, applies the patches with `patch -p1 -F0` and compiles against `java_stock/MHI2_TT_lsd.jar` into `build/carplay_hook_mhi2_tt.jar`. It also renames `hmi.evohigh` to `hmi.evohighmmikombi`, the TT's skin package. Of the bytecode patches in `tools/java/` it applies `TouchpadWidgetPatch` and the `SDSHMIListener` part of `SDSCombiPatch`, whose stock classes are the same on the TT.

## Patches

| Patch | TT difference |
|---|---|
| `AltScreenModule.patch` | reports the start and end of a CarPlay route to `TtKdk` |
| `BAPBridge.patch` | Audi navigation keeps the tile until a CarPlay route starts; the next route can stop an Audi route again |
| `CarPlayApp.patch` | no Bluetooth profile guard |
| `CarPlaySettingsUi.patch` | map on the cluster and wireless CarPlay off, console keys behind their switch and without "Media App", touchpad mode from `TtCursor`, no sound, preset, app link or WLAN parts |
| `CursorPad.patch` | touchpad cursor behind its switch, any CarPlay window size, drawn by `TtCursor` |
| `CarPlaySpeechRequestHandler.patch` | a short press of the voice key is a Siri tap only with the switch on |
| `ClusterLayerController.patch` | the renderer's visible area follows the stock maneuver tile |
| `DestinationSharingModule.patch` | opens Audi navigation after a shared place, unless "Stay in CarPlay" is chosen |
| `GatedPhoneService.patch` | calls stay stock unless the switch is on when CarPlay connects; call state only from the capture library |
| `DisplayManagerMIB2High.patch` | puts the renderer window into the maneuver tile through `TtKdkTile`; room for the cursor window in the CarPlay contexts |
| `RgdModule.patch` | route guidance runs without the cluster map when the tile is there |
| `TerminalModeSDSHandler.patch` | the voice key and the cockpit's voice state stay stock unless the switch is on |

## New classes and replaced stock classes (`src/`)

| Class | Purpose |
|---|---|
| `com.luka.carplay.tt.TtCursor` | the touchpad cursor's window: moves, fades and presses the ring |
| `com.luka.carplay.tt.TtKdk` | route state and tile area, between the shared classes and the tile |
| `com.luka.carplay.tt.TtSettings` | the feature switches, files in `/mnt/persist/carplay_tt` |
| `com.luka.carplay.tt.TtSettingsUi` | the CarPlay settings page; the options are stored by `CarPlaySettingsUi` |
| `com.luka.carplay.tt.TtWireless` | the iPhone on the hotspot, next to the phones on the cable |
| `de.audi.tghu.fwhmi.TtKdkTile` | the renderer window in the maneuver tile |
| `de.audi.tghu.connectivity.hmi.Activator` | stock class, starts the settings page |
| `de.audi.tghu.navi.app.cluster.ClusterKDKHandlerImpl` | stock class, shows the maneuver tile for a CarPlay route |

## When a patch stops applying

An edit in `java_patch/` touched lines next to a TT difference. Regenerate that one patch as described in [java_patch_cn/README.md](../java_patch_cn/README.md#when-a-patch-stops-applying), with `java_patch_mhi2_tt/` in place of `java_patch_cn/`. `scripts/audit_java_variants.sh` then checks the jar against the TT stock classes, and `make test-tt` runs the TT tests.
