#!/bin/bash
# Build the Bluetooth part of wireless CarPlay for the Audi TT: the btstack graft, the hotspot
# settings reader and the iAP2 daemon. No receiver and no Smartphone Integrator parts: those are
# MHI2Q only.
#
#   QNX_TOOLCHAIN_VARIANT=8.5 ./scripts/build_mhi2_wireless.sh
#
# The daemon needs the toolchain image with Rust (QNX_RUST_IMAGE, as in build_wireless.sh), the
# graft clang and an ARM linker (GRAFT_CC, GRAFT_LD).
# Output: build/mhi2_tt/{btstack_graft.bin,btstack_graft.json,wireless_autoconf,wireless-daemon}
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
. "$ROOT/scripts/qnx_toolchain.sh"
QNX_TOOLCHAIN_VARIANT="$(resolve_qnx_toolchain_variant)"
QNX_RUST_IMAGE="$(resolve_qnx_rust_image)"
export QNX_TOOLCHAIN_VARIANT
OUT=$ROOT/build/mhi2_tt
mkdir -p "$OUT"

python3 "$ROOT/wireless/graft/build_universal_blob.py"
# The TT has no libsqlite3.so.1, only the same API as libsqlite3_icu.so: link against that name.
docker run --rm --pull=never --platform=linux/amd64 -v "$ROOT":/src -w /src \
    "qnx65-armv7-toolchain:$QNX_TOOLCHAIN_VARIANT" bash -eu -c '
    CC=arm-unknown-nto-qnx6.5.0eabi-gcc
    for f in $(grep -oh "sqlite3_[a-z0-9_]*(" wireless/integration/wireless_autoconf.c | tr -d "(" | sort -u); do
        echo "void $f(void) {}"
    done > /tmp/stub.c
    $CC -shared -fPIC -nostdlib -Wl,-soname,libsqlite3_icu.so /tmp/stub.c -o /tmp/libsqlite3_icu.so
    $CC -std=c99 -Os -Wall -Wextra -Werror wireless/integration/wireless_autoconf.c \
        /tmp/libsqlite3_icu.so -lz -lsocket -o build/mhi2_tt/wireless_autoconf'
docker run --rm --pull=never --platform=linux/amd64 -v "$ROOT":/src -w /src "$QNX_RUST_IMAGE" \
    /opt/rust/qnx-cargo build --frozen --manifest-path /src/wireless/daemon/Cargo.toml --bin wireless-daemon

cp "$ROOT"/wireless/graft/out/btstack_graft.{bin,json} \
   "$ROOT/wireless/daemon/target/armv7-unknown-nto-qnx650/release/wireless-daemon" "$OUT/"
(cd "$OUT" && shasum -a 256 btstack_graft.bin wireless_autoconf wireless-daemon)
