#!/bin/sh
# Ground side of the fpv command link (no tunnel), after gs/gs_start.sh:
#   gs/fpv_air.py -> unix @rkfpv_cmd -> wfb_tx -p 145 ==air==> fpvd
#   gs/fpv_air.py <- udp 127.0.0.1:7002 <- wfb_rx -p 17 <==air== fpvd
# The air unit runs its half when remote_enabled is true (wfb.yaml, default).
#   sudo gs/gs_remote.sh [key]          start (or restart)
#   sudo gs/gs_remote.sh stop           (also stops gs/alink_gs.sh)
#   sudo ALINK=1 gs/gs_remote.sh        also report the link for the adaptive
#                                       link (gs/alink_gs.sh start)
# The uplink input is an abstract unix socket, so only programs on this PC
# can send commands; wfb-ng encrypts the radio side with the link keys.
HERE=$(cd "$(dirname "$0")" && pwd)
TX=$(readlink -f "$HERE/build/wfb/wfb_tx")	# real path: /proc/<pid>/exe shows that one
RX=$(readlink -f "$HERE/build/wfb/wfb_rx")	# real path: /proc/<pid>/exe shows that one
KEY=${1:-$HERE/../../openipc/keys/gs.key}
LINK_ID=7669206
TXPID=$HERE/build/remote_tx.pid
RXPID=$HERE/build/remote_rx.pid
LOG=$HERE/build/remote.log

[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }

stop() {
	for f in "$TXPID" "$RXPID"; do
		[ -f "$f" ] || continue
		p=$(cat "$f")
		# only our own process: the pid may have been reused
		case "$(readlink "/proc/$p/exe")" in "$TX"|"$RX") kill "$p" ;; esac
		rm -f "$f"
	done
}

stop
if [ "$1" = stop ]; then
	"$HERE/alink_gs.sh" stop
	echo "remote link stopped"
	exit 0
fi

[ -x "$TX" ] && [ -x "$RX" ] || { echo "no $TX / $RX; run gs/build.sh first"; exit 1; }
[ -r "$KEY" ] || { echo "no key $KEY"; exit 1; }

# the interface gs_start.sh put in monitor mode (803 = radiotap)
IF=
for n in /sys/class/net/*; do
	[ -e "$n/phy80211" ] && [ "$(cat "$n/type")" = 803 ] && IF=$(basename "$n")
done
[ -n "$IF" ] || { echo "no monitor-mode interface; run gs/gs_start.sh first"; exit 1; }

# same MCS / FEC as the air unit's telemetry link (tun_index 1, FEC 1/2)
nohup "$TX" -K "$KEY" -i "$LINK_ID" -p 145 -M 1 -B 20 -k 1 -n 2 -U rkfpv_cmd "$IF" \
	> "$LOG" 2>&1 &
echo $! > "$TXPID"
nohup "$RX" -K "$KEY" -i "$LINK_ID" -p 17 -c 127.0.0.1 -u 7002 "$IF" \
	>> "$LOG" 2>&1 &
echo $! > "$RXPID"
sleep 1
chmod 644 "$LOG"
for f in "$TXPID" "$RXPID"; do
	kill -0 "$(cat "$f")" 2>/dev/null || { echo "failed to start, see $LOG:"; tail -5 "$LOG"; stop; exit 1; }
done
echo "remote link up on $IF: try gs/fpv_air.py status"
if [ "$ALINK" = 1 ]; then
	KEY="$KEY" "$HERE/alink_gs.sh" start || exit 1
	echo "adaptive link test: gs/alink_run.py --enable"
fi
