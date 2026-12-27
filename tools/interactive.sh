#!/bin/bash
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
MAKE="${MAKE:-make}"
ISO="${ISO:-ZenOS.iso}"
USER_DIR=userland
UI=
if [ -t 0 ] && [ -t 2 ] && python3 -c 'import curses; curses.setupterm()' >/dev/null 2>&1; then
    UI=tools/tui.py
fi

checklist() {
    local title=$1 text=$2 cols=$3 tag state i=1
    shift 3
    if [ -n "$UI" ]; then
        python3 "$UI" check "$title" "$cols" "$@"
        return
    fi
    local tags=() on=()
    while [ $# -ge 3 ]; do
        tags+=("$1")
        on+=("$3")
        printf '%3d) [%s] %s %s\n' "$i" "$([ "$3" = ON ] && echo x || echo ' ')" "$1" "$2" >&2
        i=$((i + 1))
        shift 3
    done
    printf '%s\nNumbers to toggle, empty to accept: ' "$text" >&2
    read -r -a picks || picks=()
    for tag in ${picks[@]+"${picks[@]}"}; do
        [[ $tag =~ ^[0-9]+$ ]] && [ "$tag" -ge 1 ] && [ "$tag" -le "${#tags[@]}" ] || continue
        tag=$((tag - 1))
        [ "${on[$tag]}" = ON ] && on[$tag]=OFF || on[$tag]=ON
    done
    for i in "${!tags[@]}"; do
        [ "${on[$i]}" != ON ] || echo "${tags[$i]}"
    done
}

menu() {
    local title=$1 ans i=1
    shift
    if [ -n "$UI" ]; then
        python3 "$UI" menu "$title" 1 "$@"
        return
    fi
    local tags=()
    while [ $# -ge 2 ]; do
        tags+=("$1")
        printf '%3d) %s\n' "$i" "$2" >&2
        i=$((i + 1))
        shift 2
    done
    printf '%s [1]: ' "$title" >&2
    read -r ans || ans=
    [[ ${ans:=1} =~ ^[0-9]+$ ]] && [ "$ans" -ge 1 ] && [ "$ans" -le "${#tags[@]}" ] || return 1
    echo "${tags[$((ans - 1))]}"
}

steps=$(checklist "Steps" "Space toggles, Enter confirms. The kernel ISO is always built." 1 \
    deps "Check host dependencies" OFF \
    disks "Create missing disk images" ON \
    mlibc "Build mlibc" ON \
    init "Install init.run" ON \
    sync "Sync sysroot to VHD" ON) || exit 0

has() { grep -qx "$1" <<<"$steps"; }

mode=$(menu "Apps" \
    all "Build every enabled app" \
    edit "Choose, starting with enabled apps ticked" \
    pick "Choose, starting with nothing ticked" \
    none "No apps") || exit 0

bash "$USER_DIR/gen_apps.sh"
apps=()
if [ "$mode" = all ]; then
    mapfile -t apps < <(sed -n 's/=y$//p' "$USER_DIR/apps.sel")
elif [ "$mode" != none ]; then
    items=()
    while IFS='=' read -r name val; do
        [[ -n $name && $name != [0-9]* ]] || continue
        state=OFF
        [ "$mode" != edit ] || [ "$val" != y ] || state=ON
        items+=("$name" "" "$state")
    done < "$USER_DIR/apps.sel"
    chosen=$(checklist "Apps" "Space toggles, Enter confirms." 3 "${items[@]}") || exit 0
    [ -z "$chosen" ] || mapfile -t apps <<<"$chosen"
fi

disk=0; libc=0; ini=0; sync=0; vhd=0
! has disks || disk=1
! has mlibc || libc=1
! has init || ini=1
! has sync || sync=1
[ "${#apps[@]}" -eq 0 ] || [ -e "$USER_DIR/sysroot/usr/lib/libc.so" ] || libc=1
if [ "${#apps[@]}" -gt 0 ] || [ $((libc + ini + sync)) -gt 0 ]; then
    vhd=1
    [ -f ZenOS.vhd ] || disk=1
fi

fs=
if [ $disk = 1 ] && { [ ! -f ZenOS.vhd ] || [ ! -f Storage.vhd ]; }; then
    fs=$(menu "Filesystem for new disks" ext4 "ext4 (recommended)" fat "FAT32") || exit 0
fi

! has deps || $MAKE deps
[ $vhd = 0 ] || $MAKE vhdman
[ $disk = 0 ] || $MAKE disks FS="$fs"
$MAKE "$ISO"
[ $libc = 0 ] || $MAKE mlibc
[ $ini = 0 ] || $MAKE init
status=0
[ "${#apps[@]}" -eq 0 ] || bash "$USER_DIR/build_elf.sh" "${apps[@]}" || status=1
[ $sync = 0 ] || $MAKE sync_vhd || status=1
exit $status
