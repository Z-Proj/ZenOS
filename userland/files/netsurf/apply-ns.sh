#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$1"
IMG="$SRC/content/handlers/image"
if [ "${NS_REAL_IMG:-YES}" = YES ]; then
    git -C "$SRC" checkout -- content/handlers/image/Makefile content/handlers/image/image.c
    rm -f "$IMG/stbimg.c" "$IMG/stbimg.h" "$IMG/stb_image.h"
else
    "$HERE/apply-stb.sh" "$SRC"
fi
FB="$SRC/frontends/framebuffer"
if ! grep -q NSFB_KEY_DELETE "$FB/fbtk/text.c"; then
    (cd "$SRC" && git apply "$HERE/patches/netsurf-fbtk-text.patch")
fi
grep -q NSFB_KEY_DELETE "$FB/fbtk/text.c"
cp "$HERE/zen/zfiles.c" "$HERE/zen/zfiles.h" "$HERE/../../userlib.h" "$FB/"
sed 's|"../userlib.h"|"userlib.h"|' "$HERE/../../include/shelf_dialog.h" > "$FB/shelf_dialog.h"
if ! grep -q zfiles "$FB/gui.c"; then
    (cd "$SRC" && git apply "$HERE/patches/netsurf-zen-files.patch")
fi
grep -q zfiles.c "$FB/Makefile"
