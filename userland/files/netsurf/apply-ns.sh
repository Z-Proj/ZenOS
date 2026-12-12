#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$1"
IMG="$SRC/content/handlers/image"
cp "$HERE/stb/stbimg.c" "$HERE/stb/stbimg.h" "$IMG/"
cp "$HERE/../harp/stb_image.h" "$IMG/stb_image.h"
if ! grep -q stbimg.c "$IMG/Makefile"; then
    sed -i 's/^S_IMAGE_YES := image.c image_cache.c$/S_IMAGE_YES := image.c image_cache.c stbimg.c/' "$IMG/Makefile"
fi
if ! grep -q nsstb_init "$IMG/image.c"; then
    python3 - "$IMG/image.c" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
s = s.replace('#include "image/jpeg.h"\n', '#include "image/jpeg.h"\n#include "image/stbimg.h"\n', 1)
s = s.replace('#ifdef WITH_JPEG\n', '\terror = nsstb_init();\n\tif (error != NSERROR_OK)\n\t\treturn error;\n\n#ifdef WITH_JPEG\n', 1)
open(p, 'w').write(s)
PY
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
grep -q stbimg.c "$IMG/Makefile" && grep -q nsstb_init "$IMG/image.c"
