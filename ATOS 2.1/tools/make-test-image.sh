#!/bin/bash
#
# make-test-image.sh - build a test image on demand, without copying 768 MB
#
# The work directory used to accumulate dozens of full-size images (768 MB
# each) because every experiment made its own copy.  On APFS `cp -c` clones the
# base image, so a fresh test image costs almost nothing until it is written to,
# and `rm` on it gives the space straight back.
#
# Usage:
#   tools/make-test-image.sh NAME [options]
#
#   NAME                 image name, stored as work/NAME.img
#   --kernel FILE        KERNEL.SYS to install (default: build/system/KERNEL.SYS)
#   --world FILE         world image to install as \SYSTEM\WORLD.IMG
#   --marker             also install \SYSTEM\WORLD.GO (world takes over)
#   --force              overwrite an existing work/NAME.img
#   --base FILE          base image (default: work/atos-v10-clean.img)
#
# Examples:
#   tools/make-test-image.sh probe
#   tools/make-test-image.sh window --world /tmp/emutos.img --marker
#
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)

name=""
kernel="$root/build/system/KERNEL.SYS"
world=""
marker=0
force=0
base="$root/work/atos-v10-clean.img"

while [ $# -gt 0 ]; do
    case "$1" in
        --kernel) kernel=$2; shift 2 ;;
        --world)  world=$2;  shift 2 ;;
        --marker) marker=1;  shift ;;
        --force)  force=1;   shift ;;
        --base)   base=$2;   shift 2 ;;
        -h|--help) sed -n '2,30p' "$0"; exit 0 ;;
        -*) echo "nieznana opcja: $1" >&2; exit 2 ;;
        *)  name=$1; shift ;;
    esac
done

[ -n "$name" ] || { echo "brak nazwy obrazu (patrz --help)" >&2; exit 2; }
[ -f "$base" ] || { echo "brak obrazu bazowego: $base" >&2; exit 1; }
[ -f "$kernel" ] || { echo "brak KERNEL.SYS: $kernel (uruchom make TOS=1)" >&2; exit 1; }
if [ -n "$world" ] && [ ! -f "$world" ]; then
    echo "brak obrazu świata: $world" >&2; exit 1
fi

img="$root/work/$name.img"
if [ -e "$img" ] && [ "$force" -ne 1 ]; then
    echo "obraz już istnieje: $img (użyj --force, żeby nadpisać)" >&2
    exit 1
fi

# APFS clone keeps the base's blocks shared; fall back to a normal copy
# elsewhere so the script still works on non-APFS volumes.
if ! cp -c "$base" "$img" 2>/dev/null; then
    echo "uwaga: brak klonowania APFS, robię zwykłą kopię" >&2
    cp "$base" "$img"
fi

install() { python3 "$root/tools/install_boot_sys.py" "$img" "$@"; }

install "$kernel" >/dev/null
echo "jądro:      $(basename "$kernel") -> $img"

if [ -n "$world" ]; then
    install "$world" --directory SYSTEM --data >/dev/null
    echo "świat:      $(basename "$world") -> \\SYSTEM\\WORLD.IMG"
fi

if [ "$marker" -eq 1 ]; then
    printf 'go\n' > "${TMPDIR:-/tmp}/WORLD.GO.$$"
    install "${TMPDIR:-/tmp}/WORLD.GO.$$" --directory SYSTEM --data >/dev/null
    rm -f "${TMPDIR:-/tmp}/WORLD.GO.$$"
    echo "znacznik:   \\SYSTEM\\WORLD.GO (świat przejmie maszynę)"
fi

echo
echo "gotowe:     $img"
echo "zajęte:     $(du -sh "$img" | cut -f1) (klon APFS, rośnie tylko przy zapisie)"
echo "usuń przez: rm -f \"$img\""
