#!/bin/sh
set -e
for f in "$@"; do
    sed -i -e 's| -ldl||g' -e 's| -lstdc++||g' -e '/^Libs/s| -pthread||g' "$f"
    awk '
        /^Libs.private:/ { sub(/^Libs.private:/, ""); pv = pv $0; next }
        /^Requires.private:/ { sub(/^Requires.private:/, ""); rq = rq $0; next }
        { a[++n] = $0 }
        END {
            for (i = 1; i <= n; i++) {
                l = a[i]
                if (l ~ /^Libs:/ && pv != "") l = l pv
                if (l ~ /^Requires:/ && rq != "") { l = l "," rq; hr = 1 }
                print l
            }
            if (rq != "" && !hr) print "Requires: " rq
        }
    ' "$f" > "$f.tmp"
    mv "$f.tmp" "$f"
done
