#!/bin/sh
# Prints the firmware version lines for /etc/fpv/version (key=value), read
# by `fpv version` and `fpv status`. Used by mkoverlay.sh and push-update.sh.
#
#   [RKFPV_VERSION=v0.1.0-alpha.1] luckfox/version.sh [SDK]
#
# version:      RKFPV_VERSION if set (release builds), else `git describe`
#               of this repo: the last tag + commits since + -dirty for
#               uncommitted changes, or just the commit when there is no tag
# built:        UTC date (SOURCE_DATE_EPOCH if set, for repeatable builds)
# rkfpv_commit: this repo's commit
# sdk_commit:   the Luckfox SDK commit the image was built on (its rkfpv
#               changes are luckfox/sdk-patches/)
set -e

HERE=$(cd "$(dirname "$0")/.." && pwd)
SDK=${1:-${SDK:-$(cd "$HERE/.." && pwd)/luckfox-pico}}

commit=$(git -C "$HERE" rev-parse --short=9 HEAD 2>/dev/null || true)
ver=${RKFPV_VERSION:-$(git -C "$HERE" describe --tags --always --dirty --abbrev=9 2>/dev/null || true)}
sdk=$(git -C "$SDK" rev-parse --short=9 HEAD 2>/dev/null || true)
if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
	built=$(date -u -d "@$SOURCE_DATE_EPOCH" +%Y-%m-%d)
else
	built=$(date -u +%Y-%m-%d)
fi

echo "version=${ver:-unknown}"
echo "built=$built"
echo "rkfpv_commit=${commit:-unknown}"
echo "sdk_commit=${sdk:-unknown}"
