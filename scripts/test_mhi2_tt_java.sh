#!/bin/bash
# Java tests of the TT build: the maneuver tile, console keys, settings page, touchpad cursor,
# calls, Siri key, wireless phone and destination sharing. All but the tile need build/carplay_hook_mhi2_tt.jar and the TT stock HMI jar.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
. "$ROOT/scripts/java_env.sh"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
"$JAVA8_HOME/bin/javac" -source 1.4 -target 1.4 -Xlint:-options -d "$OUT" \
    "$ROOT/java_patch_mhi2_tt/src/com/luka/carplay/tt/TtKdk.java" "$ROOT/tests/TtKdkTest.java"
"$JAVA8_HOME/bin/java" -cp "$OUT" TtKdkTest

JAR="$ROOT/build/carplay_hook_mhi2_tt.jar"
STOCK="${MHI2_TT_STOCK_JAR:-$ROOT/java_stock/MHI2_TT_lsd.jar}"
if [ -f "$JAR" ] && [ -f "$STOCK" ]; then
    "$JAVA8_HOME/bin/javac" -extdirs "" -source 1.4 -target 1.4 -Xlint:-options -cp "$JAR:$STOCK" \
        -d "$OUT" "$ROOT/tests/TtKeysTest.java" "$ROOT/tests/TtCallsTest.java"
    "$JAVA8_HOME/bin/javac" -encoding UTF-8 -Xlint:-options -XDignore.symbol.file -cp "$JAR:$STOCK:$OSGI_CP" \
        -d "$OUT" "$ROOT/tests/StockPopup.java" "$ROOT/tests/DestinationSharingTest.java" \
        "$ROOT/tests/TtSettingsTest.java" "$ROOT/tests/TtCursorTest.java" \
        "$ROOT/tests/SDSCombiPatchTest.java" "$ROOT/tests/TtSiriTest.java" \
        "$ROOT/tests/TtSharedPlaceTest.java" "$ROOT/tests/TtWirelessTest.java"
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" TtKeysTest
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" TtCallsTest
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" com.luka.carplay.tt.TtSettingsTest
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" com.luka.carplay.tt.TtCursorTest
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" com.luka.carplay.tt.TtWirelessTest
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" TtSiriTest
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" com.luka.carplay.core.TtSharedPlaceTest
    # The stock TT jar lacks one eCall diagnosis interface the test proxies; borrow it.
    "$JAVA8_HOME/bin/java" -Xverify:none \
        -cp "$OUT:$JAR:$STOCK:$ROOT/java_stock/CN_MU1003_lsd.jar:$OSGI_CP" \
        com.luka.carplay.core.DestinationSharingTest
else
    echo "SKIP TtSettingsTest, TtCursorTest, TtKeysTest, TtCallsTest, TtSiriTest, TtSharedPlaceTest, DestinationSharingTest (need the TT jar and java_stock/MHI2_TT_lsd.jar)"
fi
