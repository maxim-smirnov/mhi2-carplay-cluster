#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/java_env.sh"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
"$JAVA8_HOME/bin/javac" -source 1.4 -target 1.4 -Xlint:-options -d "$OUT" \
    "$ROOT/java_patch_mhi2_tt/src/com/luka/carplay/tt/TtKdk.java" "$ROOT/tests/TtKdkTest.java"
"$JAVA8_HOME/bin/java" -cp "$OUT" TtKdkTest

# The console keys need the built jar and the TT stock classes.
JAR="$ROOT/build/carplay_hook_mhi2_tt.jar"
STOCK="${MHI2_TT_STOCK_JAR:-$ROOT/java_stock/MHI2_TT_lsd.jar}"
if [ -f "$JAR" ] && [ -f "$STOCK" ]; then
    "$JAVA8_HOME/bin/javac" -extdirs "" -source 1.4 -target 1.4 -Xlint:-options -cp "$JAR:$STOCK" \
        -d "$OUT" "$ROOT/tests/TtKeysTest.java"
    "$JAVA8_HOME/bin/java" -Xverify:none -cp "$OUT:$JAR:$STOCK:$OSGI_CP" TtKeysTest
else
    echo "SKIP TtKeysTest (needs the TT jar and java_stock/MHI2_TT_lsd.jar)"
fi
