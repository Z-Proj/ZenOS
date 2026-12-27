#!/bin/bash
set -Eeuo pipefail

VHD_MAN="$1"
VHD="$2"
STUB="$3"
TABLE="$4"
EXCLUDE=" ${5:-} "

mapfile -t APPLETS < <(sed -n '/^const char applet_names/,/^;/ s/^"\(.*\)" "\\0"$/\1/p' "$TABLE")
[ "${#APPLETS[@]}" -gt 0 ] || { echo "[!] no applets found in $TABLE"; exit 1; }

n=0
for a in "${APPLETS[@]}"; do
    case "$EXCLUDE" in *" $a "*) continue ;; esac
    case "$a" in *[!A-Za-z0-9._+-]*) continue ;; esac
    "$VHD_MAN" "$VHD" delete "/bin/$a" >/dev/null 2>&1 || true
    "$VHD_MAN" "$VHD" import "$STUB" "/bin/$a" >/dev/null
    n=$((n + 1))
done
echo "[busybox] installed $n applet launchers"
