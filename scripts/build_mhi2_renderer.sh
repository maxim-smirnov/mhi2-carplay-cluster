#!/bin/bash
# Build the window programs for MHI2 (Tegra 3, Audi TT) in Docker, both on the OpenKODE window
# layer (maneuver_render/platform_kd.c) instead of QNX Screen: the shared renderer
# maneuver_render and the touchpad cursor touch_cursor.
#
#   QNX_TOOLCHAIN_VARIANT=8.5 ./scripts/build_mhi2_renderer.sh
#
# Output: build/mhi2_tt/maneuver_render, build/mhi2_tt/touch_cursor
#
# The SDP's libEGL/libGLESv2 are named *.so.1; the unit's NVIDIA libraries are libEGL.so,
# libGLESv2.so and libKD.so. Like build_renderers.sh, link against import stubs (symbol
# names, empty bodies, the unit's SONAME) so the binary binds to the unit's real libraries.
# The stubs go to the linker by path: the SDP's own libKD.so would win a -l search.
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
    CXX=arm-unknown-nto-qnx6.5.0eabi-g++
    READELF=arm-unknown-nto-qnx6.5.0eabi-readelf
    NM=arm-unknown-nto-qnx6.5.0eabi-nm
    OUT=/src/build/mhi2_tt
    OBJ=$OUT/maneuver-objects
    STUBS=$(mktemp -d)
    mkdir -p "$OBJ"
    ABI_INCLUDE=/src/toolchain/qnx65-abi/include
    DEFS="-D__QNX__ -DPLATFORM_QNX -DPLATFORM_KD"
    cd /src/maneuver_render
    SRCS="main.c render.c maneuver.c route_path.c server.c platform_kd.c"
    SCAN="$SRCS touch_cursor.c *.h ../common/*.h"

    # gen_stub <soname> <symbol-regex>
    gen_stub() {
        grep -hoE "$2" $SCAN | sort -u | sed "s/.*/int &(void){return 0;}/" > "$STUBS/$1.c"
        $CC -shared -fPIC -Wl,-soname,"$1" "$STUBS/$1.c" -o "$STUBS/$1"
    }
    gen_stub libEGL.so    "\begl[A-Z][A-Za-z0-9]+"
    gen_stub libGLESv2.so "\bgl[A-Z][A-Za-z0-9]+"
    gen_stub libKD.so     "\bkd[A-Z][A-Za-z0-9]+"

    SCENE_OBJECTS=""
    for source in scene/scene.cpp scene/geometry.cpp scene/layout.cpp scene/lane_panel.cpp; do
        object=$OBJ/$(basename "$source" .cpp).o
        $CXX -O2 -std=c++11 -Wall -Wextra -fno-exceptions -fno-rtti $DEFS \
            -fdata-sections -ffunction-sections -I. -I../common -I"$ABI_INCLUDE" \
            -c "$source" -o "$object"
        SCENE_OBJECTS="$SCENE_OBJECTS $object"
    done
    if $NM -u $SCENE_OBJECTS | grep -E "(__cxa|_ZSt|_ZTI|_ZTV|_Zn[aw]|_Zd[al]|gxx_personality)"; then
        echo "Unexpected C++ runtime dependency in scene engine" >&2; exit 1
    fi
    $CC -O2 -std=gnu99 -Wall $DEFS -fdata-sections -ffunction-sections \
        -I. -I../common -I"$ABI_INCLUDE" $SRCS $SCENE_OBJECTS \
        -o $OUT/maneuver_render \
        -Wl,--gc-sections -Wl,--allow-shlib-undefined \
        "$STUBS/libEGL.so" "$STUBS/libGLESv2.so" "$STUBS/libKD.so" -lsocket -lm
    # Of cursor_overlay.c only the drawing is used; the linker drops its QNX Screen part.
    $CC -O2 -std=gnu99 -Wall -marm -mfpu=neon -mfloat-abi=softfp $DEFS -DKD_DISPLAYABLE_ID=97 \
        -fdata-sections -ffunction-sections -I. -I../common -I../hook -I"$ABI_INCLUDE" \
        touch_cursor.c platform_kd.c ../hook/touch_cursor/cursor_overlay.c \
        -o $OUT/touch_cursor \
        -Wl,--gc-sections -Wl,--allow-shlib-undefined \
        "$STUBS/libEGL.so" "$STUBS/libGLESv2.so" "$STUBS/libKD.so" -lsocket -lm
    rm -rf "$STUBS"

    # The unit has no libscreen and no *.so.1 GL libraries.
    for program in maneuver_render touch_cursor; do
        needed=$($READELF -d $OUT/$program | sed -n "s/.*(NEEDED).*\[\(.*\)\]/\1/p" | tr "\n" " ")
        echo "  $program NEEDED: $needed"
        for lib in $needed; do
            case $lib in
            libEGL.so|libGLESv2.so|libKD.so|libsocket.so.3|libm.so.2|libc.so.3) ;;
            *) echo "Unexpected library dependency: $lib" >&2; exit 1 ;;
            esac
        done
        $READELF -h $OUT/$program | grep -E "Class:|Machine:"
    done
    echo "Built build/mhi2_tt/maneuver_render (displayable 98) and touch_cursor (97)"
'
