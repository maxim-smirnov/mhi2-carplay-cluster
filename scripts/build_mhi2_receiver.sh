#!/bin/bash
# Build the wireless receiver for MHI2 (Tegra 3, Audi TT) in Docker: a slim dio_manager
# preload, separate from the MHI2Q dio_manager hook.
#
#   QNX_TOOLCHAIN_VARIANT=8.5 ./scripts/build_mhi2_receiver.sh
#
# Output: build/mhi2_tt/libcarplay_receiver.so
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VARIANT="${QNX_TOOLCHAIN_VARIANT:-latest}"
case "$VARIANT" in latest|4.9|8.5) ;; *) echo "Invalid QNX_TOOLCHAIN_VARIANT" >&2; exit 2 ;; esac
IMAGE="qnx65-armv7-toolchain:$VARIANT"
if ! images=$(docker image ls -q --filter "reference=$IMAGE") || [ -z "$images" ]; then
    echo "Missing local Docker toolchain: $IMAGE" >&2
    echo "Build https://github.com/luka-dev/qnx65-armv7-toolchain, then rerun this script." >&2
    exit 1
fi
mkdir -p "$ROOT/build/mhi2_tt"
export QNX_TOOLCHAIN_VARIANT="$VARIANT"
python3 "$ROOT/hook/wireless/build_pairing.py"
python3 "$ROOT/hook/wireless/build_opus.py"
python3 "$ROOT/hook/mhi2/build_faad.py"
docker run --rm --pull=never --platform=linux/amd64 -v "$ROOT":/src "$IMAGE" bash -eu -c '
    export PATH=/opt/qnx650/host/linux/x86/usr/bin:$PATH
    export QNX_HOST=/opt/qnx650/host/linux/x86 QNX_TARGET=/opt/qnx650/target/qnx6
    CC=arm-unknown-nto-qnx6.5.0eabi-gcc
    NM=arm-unknown-nto-qnx6.5.0eabi-nm
    READELF=arm-unknown-nto-qnx6.5.0eabi-readelf
    cd /src/hook
    SO=/src/build/mhi2_tt/libcarplay_receiver.so
    CODECS=/src/build/wireless-codecs
    FLAGS="-fPIC -O2 -std=gnu99 -marm -mfpu=neon -mfloat-abi=softfp -mno-unaligned-access
        -D__QNX__ -fvisibility=hidden -fdata-sections -ffunction-sections
        -I. -I/src/toolchain/qnx65-abi/include -I$CODECS/opus-1.5.2/include -I$CODECS/faad2-2.11.4/include"
    $CC $FLAGS -Dcp_audio_codec_formats=cp_audio_codec_formats_all -c wireless/audio_codec.c -o /tmp/audio_codec.o
    $CC -shared $FLAGS \
        mhi2/receiver.c mhi2/phone_link.c mhi2/phone_status.c mhi2/receiver_modules.c mhi2/aac_decoder.c /tmp/audio_codec.o \
        wireless/audio_queue.c wireless/audio_stream.c \
        wireless/wireless_hook.c wireless/media.c wireless/advertisement.c wireless/iap_channel.c \
        wireless/mainhigh_control.c wireless/stock210_abi.c \
        framework/hook_framework.c framework/airplay_seams.c framework/http210_seams.c \
        framework/iap2_protocol.c framework/state_trace.c framework/signal_guard.c framework/logging.c \
        /src/build/wireless-sdk/libwireless_pairing.a \
        $CODECS/opus-qnx/.libs/libopus.a $CODECS/faad-qnx/libfaad.a -lbacktrace \
        -Wl,--no-undefined -Wl,--gc-sections -Wl,-soname,libcarplay_receiver.so \
        -Wl,--version-script=mhi2/receiver.exports.map -lsocket -lm -lc -o "$SO"
    $NM -D --defined-only "$SO" | awk "NF >= 3 {print \$3}" | sort > /tmp/receiver.actual
    sed -n "/global:/,/local:/s/^ *\([A-Za-z0-9_]*\);$/\1/p" mhi2/receiver.exports.map | sort > /tmp/receiver.expected
    diff -u /tmp/receiver.expected /tmp/receiver.actual
    if $NM "$SO" | grep -Eq "emutls|__cxa_throw|__gxx_personality"; then
        echo "Unsupported TLS/C++ runtime in the receiver library" >&2; exit 1
    fi
    if $NM -D --undefined-only "$SO" | grep -Eq " (cp280_|cp_pair_|xpc_)|Nme|Cinemo|snd_pcm|OMX"; then
        echo "MHI2Q dependency in the receiver library" >&2; exit 1
    fi
    if [ -n "$($READELF -lW "$SO" | grep "LOAD.*RWE")" ]; then echo "Writable code" >&2; exit 1; fi
    echo "Built $SO"
'
