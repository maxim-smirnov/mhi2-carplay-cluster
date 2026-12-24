#!/bin/bash
# Every host test of the Audi TT (MHI2) build. run_tests.sh runs it too.
#
#   ./scripts/test_mhi2_tt.sh
#   MHI2_TT_FIRMWARE=<extracted firmware> ./scripts/test_mhi2_tt.sh   # installer on the unit's files
#
# One at a time: the capture, subscription, destination, vehicle, cover and call tests share port 19810.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

printf '%-32s ' mhi2_tt_java_test
bash scripts/test_mhi2_tt_java.sh

printf '%-32s ' touch_cursor_test
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cc -std=c99 -D_DEFAULT_SOURCE -DENABLE_LOGGING=0 -fsanitize=address,undefined \
    tests/touch_cursor_test.c -o "$T/touch_cursor" -lpthread -lm
"$T/touch_cursor"

for name in mhi2_aac mhi2_tt_installer mhi2_tt_package mhi2_tt_card mhi2_tt_tools mhi2_capture mhi2_subscription \
            mhi2_destination mhi2_vehicle mhi2_cover mhi2_calls mhi2_phone_link mhi2_iap2_config; do
    printf '%-32s ' "${name}_test"
    python3 -I "tests/test_$name.py"
done
