#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
. "$ROOT/scripts/java_env.sh"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
"$JAVA8_HOME/bin/javac" -source 1.4 -target 1.4 -Xlint:-options -d "$OUT" \
    "$ROOT/java_patch_mhi2_tt/src/com/luka/carplay/tt/TtKdk.java" "$ROOT/tests/TtKdkTest.java"
"$JAVA8_HOME/bin/java" -cp "$OUT" TtKdkTest
