#!/bin/sh
# Vendor a pinned EmuTOS tree into port/emutos and apply the ATOS patches.
#
#   tools/vendor_emutos.sh /path/to/pristine/emutos
#
# The source must be a clean checkout of the revision in port/UPSTREAM: the
# local work/emutos-build is a build tree with obj/, images and objects from
# mixed targets and must not be copied (that is exactly how stale-object links
# break, see STRATEGIA-ZGODNOSCI-TOS.md "drzewo referencyjne nie lubi mieszania
# celow").
set -eu

src=${1:?usage: vendor_emutos.sh <pristine emutos tree>}
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
dir="$here/port/emutos"
rev=$(sed -n 's/^revision *= *//p' "$here/port/UPSTREAM")

test -f "$src/Makefile" || { echo "not an EmuTOS tree: $src" >&2; exit 1; }
test -f "$src/aes/gemgraf.c" || { echo "not a complete EmuTOS tree: $src" >&2; exit 1; }
# Upstream tracks obj/readme.txt, so the mere presence of obj/ means nothing.
# A build tree is one with object files in it - that is what must not be copied.
if test -n "$(find "$src/obj" -name '*.o' -print -quit 2>/dev/null)"; then
    echo "warning: $src/obj has object files - vendor from a pristine checkout, not a build tree" >&2
fi
if test -n "$rev" && command -v git >/dev/null 2>&1 && test -d "$src/.git"; then
    have=$(git -C "$src" rev-parse HEAD 2>/dev/null || true)
    if test -n "$have" && test "$have" != "$rev"; then
        echo "revision mismatch: tree is $have, port/UPSTREAM pins $rev" >&2
        exit 1
    fi
fi

rm -rf "$dir"
mkdir -p "$dir"
( cd "$src" && tar -cf - \
    --exclude='*.img' --exclude='*.prg' --exclude='*.zip' --exclude='.git' \
    --exclude='*.o' --exclude='*.d' --exclude='*.a' --exclude='*.elf' \
    --exclude='*.map' . ) | ( cd "$dir" && tar -xf - )

for p in "$here"/port/patches/*.patch; do
    test -f "$p" || continue
    echo "applying $(basename "$p")"
    ( cd "$dir" && patch -p1 --batch < "$p" )
done

echo "vendored EmuTOS $rev into port/emutos"
echo "next: build the world image with MACHINE_ATOS (see docs/TOSBOX-PLAN-20261025.md §0.3)"
