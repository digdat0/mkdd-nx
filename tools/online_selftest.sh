#!/bin/bash
# Builds and runs the online protocol self test (tools/online_selftest.c). Re-enters C:\msys64's UCRT64 shell (its gcc).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
if [ -z "$MKDD_IN_UCRT" ]; then
    exec /c/msys64/usr/bin/env MSYSTEM=UCRT64 CHERE_INVOKING=1 MKDD_IN_UCRT=1 /c/msys64/usr/bin/bash -lc "'$HERE/online_selftest.sh'"
fi
OUT=/tmp/online_selftest.exe
gcc -O1 -g -Wall -Wextra -Wno-unused-parameter -o "$OUT" "$HERE/online_selftest.c" "$HERE/../runtime/online_core.c"
"$OUT"
