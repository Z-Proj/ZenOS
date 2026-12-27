#!/bin/bash
set -Eeuo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."

FILES_DIR="userland/files"
VHD_PATH="ZenOS.vhd"
VHD_MAN="./vhd_man"
DEPS_CONF="userland/apps.conf"
SEL_CONF="userland/apps.sel"
MAKE="${MAKE:-make}"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"

[ -x "$VHD_MAN" ]   || { echo "[!] vhd_man not found"; exit 1; }
[ -f "$VHD_PATH" ]  || { echo "[!] VHD not found"; exit 1; }
[ -f "$DEPS_CONF" ] || { echo "[!] $DEPS_CONF not found"; exit 1; }

"$VHD_MAN" "$VHD_PATH" mkdir /bin || true

declare -A DEPS STATE
FAILED=()

while IFS='=' read -r name deps; do
    name="${name//[[:space:]]/}"
    [ -z "$name" ] || DEPS["$name"]="$deps"
done < "$DEPS_CONF"

build() {
    local node="$1" app="${1%%:*}" goal=install dep ok=1
    case "${STATE[$node]:-}" in
        done) return 0 ;;
        failed) return 1 ;;
        busy) echo "[!] Dependency cycle at $node"; return 1 ;;
    esac
    [ "$node" = "$app" ] || goal="${node#*:}"
    if [ ! -f "$FILES_DIR/$app/makefile" ]; then
        echo "[!] $node: no makefile"
        STATE[$node]=failed
        FAILED+=("$node")
        return 1
    fi
    STATE[$node]=busy
    for dep in ${DEPS[$node]:-}; do
        build "$dep" || { echo "[!] $node needs $dep, which failed"; ok=0; }
    done
    if [ "$ok" = 1 ]; then
        echo "[*] Building $node"
        "$MAKE" -C "$FILES_DIR/$app" "$goal" -j"$JOBS" --no-print-directory || ok=0
    fi
    if [ "$ok" = 1 ]; then
        STATE[$node]=done
        echo "[✓] $node"
    else
        STATE[$node]=failed
        FAILED+=("$node")
        return 1
    fi
}

TARGETS=("$@")
if [ "$#" -eq 0 ]; then
    bash userland/gen_apps.sh
    mapfile -t TARGETS < <(sed -n 's/=y$//p' "$SEL_CONF")
fi

for target in "${TARGETS[@]}"; do
    build "$target" || true
done

if [ "${#FAILED[@]}" -ne 0 ]; then
    echo "[!] ${#FAILED[@]} failed:"
    printf '     - %s\n' "${FAILED[@]}"
    exit 1
fi
echo "[✓] All apps built and imported"
