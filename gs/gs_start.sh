#!/bin/sh
# Bench ground station on a Linux PC:
#   USB adapter -> monitor -> wfb_rx -> udp 127.0.0.1:5600
# Adapters:
#   au  RTL8812AU on svpcom's wfb driver (88XXau_wfb, built by gs/build.sh)
#   cu  RTL8812CU / 8822CU on the kernel's own rtw88_8822cu driver (no build)
# Default: cu when an rtw88_8822cu interface is up, else au.
# Build first with gs/build.sh (as the normal user; for cu only wfb_rx is
# needed), then run this with sudo.
#   sudo gs/gs_start.sh [channel] [key]
#   sudo ADAPTER=au gs/gs_start.sh      # pick the adapter by hand
#   sudo LOG_MS=200 gs/gs_start.sh      # statistics every 200 ms
#   sudo ALINK=1 gs/gs_start.sh         # also report the link to the air unit
#                                       # (adaptive link, gs/alink_gs.sh; 200 ms statistics)
HERE=$(cd "$(dirname "$0")" && pwd)
CH=${1:-161}
KEY=${2:-$HERE/../../openipc/keys/gs.key}
KO=$HERE/build/svp8812/88XXau_wfb.ko
RX=$(readlink -f "$HERE/build/wfb/wfb_rx")	# real path: /proc/<pid>/exe shows that one
LOG=$HERE/build/wfb_rx.log
[ "$ALINK" = 1 ] && : "${LOG_MS:=200}"
: "${LOG_MS:=1000}"

[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
[ -x "$RX" ] || { echo "no $RX; run gs/build.sh first"; exit 1; }

# interface whose driver (sysfs name) is $1
find_if() {
	IF=""
	for n in /sys/class/net/*; do
		[ -e "$n/phy80211" ] || continue
		[ "$(basename "$(readlink -f "$n/device/driver")")" = "$1" ] && IF=$(basename "$n")
	done
}

if [ -z "$ADAPTER" ]; then
	find_if rtw_8822cu
	[ -n "$IF" ] && ADAPTER=cu || ADAPTER=au
fi

case "$ADAPTER" in
au)
	if lsmod | grep -q '^88XXau '; then
		echo "another 88XXau driver is loaded; reboot or rmmod it first"
		exit 1
	fi
	lsmod | grep -q '^88XXau_wfb' || insmod "$KO" || exit 1
	drv=rtl88xxau_wfb
	;;
cu)
	# loaded by the kernel when the adapter is plugged in
	drv=rtw_8822cu
	;;
*)
	echo "ADAPTER must be au or cu"
	exit 1
	;;
esac

for i in 1 2 3 4 5 6 7 8 9 10; do
	find_if "$drv"
	[ -n "$IF" ] && break
	sleep 1
done
# udev renames the driver's "wlan0" to wlx<mac> a moment later
udevadm settle -t 5 2>/dev/null || sleep 2
find_if "$drv"
[ -n "$IF" ] || { echo "no $ADAPTER interface ($drv) found"; ls /sys/class/net; exit 1; }
echo "interface: $IF ($drv)"

# keep NetworkManager / wpa_supplicant off it, or they put it back to managed
nmcli dev set "$IF" managed no 2>/dev/null || true
sleep 1
# per-interface iw commands only; "iw dev" dumps every wiphy
for try in 1 2 3; do
	ip link set "$IF" down
	timeout 10 iw dev "$IF" set type monitor || exit 1
	ip link set "$IF" up
	timeout 10 iw dev "$IF" set channel "$CH" HT20 || exit 1
	sleep 1
	# 803 = ARPHRD_IEEE80211_RADIOTAP, i.e. monitor mode stuck
	[ "$(cat /sys/class/net/$IF/type)" = 803 ] && break
	echo "interface went back to managed, retrying ($try)"
done
[ "$(cat /sys/class/net/$IF/type)" = 803 ] || { echo "could not keep $IF in monitor mode"; exit 1; }
echo "monitor, channel $CH HT20"

# only our wfb_rx (matched by its binary, not by a pattern)
for p in $(pidof wfb_rx); do
	[ "$(readlink "/proc/$p/exe")" = "$RX" ] && kill "$p"
done
nohup "$RX" -K "$KEY" -i 7669206 -p 0 -c 127.0.0.1 -u 5600 -l "$LOG_MS" "$IF" > "$LOG" 2>&1 &
sleep 0.5
chmod 644 "$LOG"
sleep 3
echo "--- $LOG"
tail -5 "$LOG"
if [ "$ALINK" = 1 ]; then
	echo "---"
	KEY="$KEY" "$HERE/alink_gs.sh" start
fi
