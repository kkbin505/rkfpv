#!/bin/sh
# Applies rkfpv's changes to the Luckfox SDK (luckfox/sdk-patches/*.patch:
# device trees, kernel config, dwc3, SC3336 driver, CSI-2, adbd name,
# Buildroot packages). Safe to run again: patches already in the tree are
# skipped.
#
#   luckfox/apply-sdk-patches.sh [SDK]
#
# The SDK must be a git checkout of https://github.com/LuckfoxTECH/luckfox-pico
# (a shallow clone is enough). The patches were made on SDK_COMMIT below;
# another commit usually works and is reported.
#
# Not here, because mkoverlay.sh does them for the board it builds: the
# partition tables, oem-into-rootfs and CMA size in the BoardConfig files,
# and the overlay-rkfpv hook.
#
# Buildroot's own source is unpacked by the first ./build.sh. Run this
# script again after that: it adds the libffi GCC 14 fix
# (luckfox/patches/buildroot/libffi) to the unpacked tree.
set -e

SDK_COMMIT=824b817f889c2cbff1d48fcdb18ab494a68f69d1

HERE=$(cd "$(dirname "$0")/.." && pwd)
SDK=${1:-${SDK:-$(cd "$HERE/.." && pwd)/luckfox-pico}}
PATCHES=$HERE/luckfox/sdk-patches

git -C "$SDK" rev-parse --git-dir > /dev/null 2>&1 || { echo "not a git checkout: $SDK" >&2; exit 1; }
head=$(git -C "$SDK" rev-parse HEAD)
[ "$head" = "$SDK_COMMIT" ] || echo "note: SDK is at $head, the patches were made on $SDK_COMMIT"

applied=0; skipped=0
for p in "$PATCHES"/*.patch; do
	n=$(basename "$p")
	if git -C "$SDK" apply --reverse --check "$p" 2> /dev/null; then
		echo "already applied: $n"; skipped=$((skipped + 1))
	elif git -C "$SDK" apply --check "$p" 2> /dev/null; then
		git -C "$SDK" apply "$p"
		echo "applied:         $n"; applied=$((applied + 1))
	else
		echo "does not apply:  $n" >&2
		git -C "$SDK" apply --check "$p" || true
		exit 1
	fi
done
echo "$applied applied, $skipped already in the tree"

# libffi fix in the unpacked Buildroot (host-libffi does not build with GCC 14)
found=0
for br in "$SDK"/sysdrv/source/buildroot/buildroot-*/; do
	[ -d "$br/package/libffi" ] || continue
	found=1
	for f in "$HERE"/luckfox/patches/buildroot/libffi/*.patch; do
		if cmp -s "$f" "$br/package/libffi/$(basename "$f")"; then
			echo "already in buildroot: libffi/$(basename "$f")"
		else
			cp "$f" "$br/package/libffi/"
			echo "added to buildroot:   libffi/$(basename "$f")"
		fi
	done
done
[ "$found" = 1 ] || echo "Buildroot not unpacked yet: run this again after the first ./build.sh (libffi fix)"
