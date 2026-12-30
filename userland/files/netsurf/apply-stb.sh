#!/bin/bash
set -Eeuo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$1"
IMG="$SRC/content/handlers/image"
cp "$HERE/stb/stbimg.c" "$HERE/stb/stbimg.h" "$IMG/"
cp "$HERE/../../include/stb_image.h" "$IMG/stb_image.h"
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
grep -q stbimg.c "$IMG/Makefile" && grep -q nsstb_init "$IMG/image.c"
