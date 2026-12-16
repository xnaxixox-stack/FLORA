#!/bin/sh
# FLORA's tests: its own engine and panel checks (any C compiler), then the fm1-base host simulator's script.
set -e
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
OUT=app/build/test
mkdir -p "$OUT"
$CC -std=c99 -O2 -DFLORA_TEST -Iapp app/host_test/test_engine.c app/flora_engine.c -lm -o "$OUT/test_engine"
"$OUT/test_engine" "$OUT"
$CC -std=gnu99 -O1 -DFLORA_TEST -DPLAT_HOST -Iapp -Iapp/host_test/inc app/host_test/stub_app.c app/flora_engine.c -lm \
    -o "$OUT/test_app"
"$OUT/test_app"
if [ "${SKIP_SIM:-0}" != 1 ]; then
    ./build.sh --host
    app/build/host/flora_host app/tests/basic.txt app/build/host
fi
