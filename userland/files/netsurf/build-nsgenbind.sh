#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
WORK="${NS_WORK:-$ROOT/userland/temp/nswork}"
HOST="$WORK/hosttools"
for t in flex bison cc make; do
    command -v "$t" >/dev/null || { echo "failed: host tool '$t' missing (needed for nsgenbind)"; exit 1; }
done
unset CC CFLAGS LDFLAGS AR PKG_CONFIG_PATH PKG_CONFIG_LIBDIR
cd "$WORK"
[ -d nsgenbind ] || git clone -q --depth 1 https://github.com/netsurf-browser/nsgenbind
cd nsgenbind
make clean >/dev/null 2>&1 || true
make -j"$(nproc)" PREFIX="$HOST" NSSHARED="$WORK/buildsystem" BUILD=release CC=cc BUILD_CC=cc install >"$WORK/nsgenbind.log" 2>&1 \
    || { tail -n 40 "$WORK/nsgenbind.log"; echo "failed: nsgenbind (see $WORK/nsgenbind.log)"; exit 1; }
echo "done: $HOST/bin/nsgenbind"
