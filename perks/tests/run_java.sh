#!/bin/sh
# Compiles the app files against android.jar and runs the parsing tests with org.json.
#   ANDROID_JAR=.../android.jar ORG_JSON=.../json classes dir or jar  sh tests/run_java.sh
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mktemp -d)
javac -nowarn -encoding UTF-8 -source 8 -target 8 -Xlint:-options -cp "$ANDROID_JAR" -d "$OUT" "$ROOT"/android/*.java
javac -nowarn -encoding UTF-8 -cp "$OUT:$ORG_JSON" -d "$OUT" "$ROOT"/tests/java/PerksDataTest.java
# org.json first, so the real implementation wins over android.jar's stubs.
java -cp "$ORG_JSON:$OUT:$ANDROID_JAR" PerksDataTest "$ROOT"
