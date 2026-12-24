#!/bin/bash
# Assemble the Audi TT M.I.B. cards from the current tree: an install card with the jar, the
# iAP2 capture, the maneuver renderer, the touchpad cursor and wireless CarPlay, an uninstall card, and a tools card (logs and marker files, for a unit without a shell).
#
#   JXE2JAR=<jxe2jar checkout> QNX_TOOLCHAIN_VARIANT=8.5 ./scripts/prepare_mhi2_tt_install.sh
#   SKIP_BUILD=1 ./scripts/prepare_mhi2_tt_install.sh    # reuse what build/ holds
#   NO_CAPTURE=1 / NO_RENDERER=1                          # leave that part off the card (the cursor goes with the renderer)
#   NO_WIRELESS=1                                         # leave wireless CarPlay off the card
#
# Output: build/card_mhi2_tt/ + build/card_mhi2_tt.zip: everything on one card, to copy over
#         a M.I.B. 3.7.1 card. The same parts as separate cards:
#         build/install_mhi2_tt/mod/ + build/install_mhi2_tt.zip
#         build/uninstall_mhi2_tt/mod/ + build/uninstall_mhi2_tt.zip
#         build/tools_mhi2_tt/mod/ + build/tools_mhi2_tt.zip
# Copy mod/ (or the zip's contents) to the root of an empty FAT32 card.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD="${BUILD_DIR:-$PROJECT_DIR/build}"

if [ -z "${SKIP_BUILD:-}" ]; then
    "$SCRIPT_DIR/build_java.sh"
    [ -n "${NO_CAPTURE:-}" ] || "$SCRIPT_DIR/build_mhi2_capture.sh"
    [ -n "${NO_RENDERER:-}" ] || "$SCRIPT_DIR/build_mhi2_renderer.sh"
    [ -n "${NO_WIRELESS:-}" ] || "$SCRIPT_DIR/build_mhi2_wireless.sh"
    [ -n "${NO_WIRELESS:-}" ] || "$SCRIPT_DIR/build_mhi2_receiver.sh"
fi

need() { [ -f "$1" ] || { echo "error: no $1${2:+ ($2)}" >&2; exit 1; }; }
JAR="$BUILD/carplay_hook_mhi2_tt.jar"
LIB="$BUILD/mhi2_tt/libcarplay_iap2_capture.so"
RENDERER="$BUILD/mhi2_tt/maneuver_render"
CURSOR="$BUILD/mhi2_tt/touch_cursor"
WIRELESS_FILES="wireless-daemon wireless_autoconf btstack_graft.bin btstack_graft.json
    libcarplay_receiver.so"
ATLAS="$PROJECT_DIR/maneuver_render/resources/flag_atlas.rgba"
need "$JAR" "build_java.sh needs java_stock/MHI2_TT_lsd.jar"
[ -n "${NO_CAPTURE:-}" ] || need "$LIB" "run build_mhi2_capture.sh"
[ -n "${NO_RENDERER:-}" ] || need "$RENDERER" "run build_mhi2_renderer.sh"
[ -n "${NO_RENDERER:-}" ] || need "$CURSOR" "run build_mhi2_renderer.sh"
if [ -z "${NO_WIRELESS:-}" ]; then
    for f in $WIRELESS_FILES; do need "$BUILD/mhi2_tt/$f" "run build_mhi2_wireless.sh and build_mhi2_receiver.sh"; done
fi

INSTALL="$BUILD/install_mhi2_tt"
UNINSTALL="$BUILD/uninstall_mhi2_tt"
TOOLS="$BUILD/tools_mhi2_tt"
CARD="$BUILD/card_mhi2_tt"
rm -rf "$INSTALL" "$INSTALL.zip" "$UNINSTALL" "$UNINSTALL.zip" "$TOOLS" "$TOOLS.zip" "$CARD" "$CARD.zip"
mkdir -p "$INSTALL/mod/carplay" "$UNINSTALL/mod" "$TOOLS/mod"

SRC="$PROJECT_DIR/install_MoreIncredibleBash_mhi2_tt/mod"
cp "$SRC/custom.sh" "$SRC/command.sh" "$SRC/mm-ipod-wrapper.sh" "$INSTALL/mod/"
cp "$JAR" "$INSTALL/mod/carplay/"
[ -n "${NO_CAPTURE:-}" ] || cp "$LIB" "$INSTALL/mod/carplay/"
[ -n "${NO_RENDERER:-}" ] || cp "$RENDERER" "$ATLAS" "$CURSOR" "$INSTALL/mod/carplay/"
if [ -z "${NO_WIRELESS:-}" ]; then
    cp "$SRC/btstack-wrapper.sh" "$SRC/dio-wrapper.sh" "$SRC/wireless-start.sh" "$SRC/wireless-firewall.sed" "$INSTALL/mod/"
    for f in $WIRELESS_FILES; do cp "$BUILD/mhi2_tt/$f" "$INSTALL/mod/carplay/"; done
    cp "$PROJECT_DIR/deploy/binpatch/btstack_patcher.py" "$PROJECT_DIR/deploy/binpatch/wireless_install.py" "$INSTALL/mod/carplay/"
fi
cp "$PROJECT_DIR/uninstall_MoreIncredibleBash_mhi2_tt/mod/custom.sh" \
   "$PROJECT_DIR/uninstall_MoreIncredibleBash_mhi2_tt/mod/command.sh" "$UNINSTALL/mod/"
cp "$PROJECT_DIR/tools_MoreIncredibleBash_mhi2_tt/mod/"* "$TOOLS/mod/"

VERSION="$(git -C "$PROJECT_DIR" describe --always --dirty 2>/dev/null || echo unknown) $(date -u +%Y-%m-%dT%H:%MZ)"
echo "$VERSION" > "$INSTALL/mod/carplay/VERSION"

python3 -I - "$INSTALL" "$UNINSTALL" "$TOOLS" "$CARD" "$PROJECT_DIR" <<'PY'
import hashlib, pathlib, shutil, sys, zipfile
install, uninstall, tools, one, project = (pathlib.Path(p) for p in sys.argv[1:])
carplay = install / 'mod/carplay'
sums = ''.join(f'{hashlib.sha256(f.read_bytes()).hexdigest()}  {f.name}\n'
               for f in sorted(carplay.iterdir()) if f.name != 'SHA256SUMS')
(carplay / 'SHA256SUMS').write_text(sums)
skip = shutil.ignore_patterns('.DS_Store')
shutil.copytree(project / 'card_MoreIncredibleBash_mhi2_tt', one, ignore=skip)
shutil.copytree(project / 'rescue_MoreIncredibleBash_mhi2_tt', one / 'rescue', ignore=skip)
for name, card in (('install', install), ('uninstall', uninstall), ('tools', tools)):
    shutil.copytree(card / 'mod', one / 'mod' / name)
for card in (install, uninstall, tools, one):
    with zipfile.ZipFile(f'{card}.zip', 'w', zipfile.ZIP_DEFLATED) as z:
        for f in sorted(card.rglob('*')):
            if f.is_file():
                z.write(f, f.relative_to(card).as_posix())
PY

echo "One card:       $CARD  ($CARD.zip)"
echo "Install card:   $INSTALL/mod  ($INSTALL.zip)"
echo "Uninstall card: $UNINSTALL/mod  ($UNINSTALL.zip)"
echo "Tools card:     $TOOLS/mod  ($TOOLS.zip)"
echo "Version: $VERSION"
ls -l "$INSTALL/mod/carplay" | sed 1d
