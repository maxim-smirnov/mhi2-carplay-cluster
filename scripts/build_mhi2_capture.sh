#!/bin/bash
# Build the iAP2 capture for MHI2 (Tegra 3, Audi TT) in Docker: a slim mm-ipod preload,
# separate from the MHI2Q dio_manager hook.
#
#   QNX_TOOLCHAIN_VARIANT=8.5 ./scripts/build_mhi2_capture.sh
#
# Output: build/mhi2_tt/libcarplay_iap2_capture.so
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VARIANT="${QNX_TOOLCHAIN_VARIANT:-latest}"
case "$VARIANT" in latest|4.9|8.5) ;; *) echo "Invalid QNX_TOOLCHAIN_VARIANT" >&2; exit 2 ;; esac
IMAGE="qnx65-armv7-toolchain:$VARIANT"
# Docker Desktop can list/run a foreign-architecture manifest while image
# inspect reports it missing. Query the local inventory and never pull implicitly.
if ! images=$(docker image ls -q --filter "reference=$IMAGE") || [ -z "$images" ]; then
    echo "Missing local Docker toolchain: $IMAGE" >&2
    echo "Build https://github.com/luka-dev/qnx65-armv7-toolchain, then rerun this script." >&2
    exit 1
fi
mkdir -p "$ROOT/build/mhi2_tt"
docker run --rm --pull=never --platform=linux/amd64 -v "$ROOT":/src "$IMAGE" bash -eu -c '
    export PATH=/opt/qnx650/host/linux/x86/usr/bin:$PATH
    export QNX_HOST=/opt/qnx650/host/linux/x86 QNX_TARGET=/opt/qnx650/target/qnx6
    CC=arm-unknown-nto-qnx6.5.0eabi-gcc
    NM=arm-unknown-nto-qnx6.5.0eabi-nm
    READELF=arm-unknown-nto-qnx6.5.0eabi-readelf
    cd /src/hook
    SO=/src/build/mhi2_tt/libcarplay_iap2_capture.so
    $CC -shared -fPIC -O2 -std=gnu99 -Wall -Wextra -marm -mfpu=neon -mfloat-abi=softfp \
        -D__QNX__ -fvisibility=hidden -I. \
        mhi2/capture.c mhi2/cover.c mhi2/zlib_unit.c mhi2/subscription.c mhi2/transport.c \
        mhi2/detour.c mhi2/trampoline.S \
        routeguidance/rgd_hook.c routeguidance/rgd_tlv.c destination/dest_hook.c vehicle/vehicle_hook.c \
        telephony/tel_hook.c \
        coverart/coverart_hook.c coverart/coverart_stream.c coverart/jpeg_safety.c \
        framework/iap2_protocol.c framework/bus.c framework/signal_guard.c framework/logging.c \
        -Wl,--no-undefined -Wl,-soname,libcarplay_iap2_capture.so \
        -Wl,--version-script=mhi2/capture.exports.map -lsocket -lm -lc -o "$SO"
    $NM -D --defined-only "$SO" | awk "NF >= 3 {print \$3}" | sort > /tmp/capture.actual
    printf "%s\n" carplay_on_iap2_msg dlopen mhi2_capture_link mhi2_capture_link_enable resmgr_attach > /tmp/capture.expected
    diff -u /tmp/capture.expected /tmp/capture.actual
    if $NM "$SO" | grep -Eq "emutls|__cxa_throw|__gxx_personality"; then
        echo "Unsupported TLS/C++ runtime in capture library" >&2; exit 1
    fi
    if $NM -D --undefined-only "$SO" | grep -Eq "Nme|Cinemo|AirPlay|snd_pcm"; then
        echo "MHI2Q dependency in capture library" >&2; exit 1
    fi
    $READELF -h "$SO" | grep -E "Class:|Machine:|Flags:"
    echo "Built $SO (capture; subscription requires explicit opt-in)"
'
