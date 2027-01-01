#!/bin/sh
# Adaptive link, ground side on the Linux PC: reports what the video link
# looks like to the air unit, in the PixelPilot / OpenIPC alink_gs format,
# so rkfpv (link_control = alink, alink_signal = snr) picks the MCS.
#
#   wfb_rx statistics (gs_start.sh's log) -> this -> wfb_tx -p 160 ==air==> rkfpv
#
#   sudo gs/alink_gs.sh                  # in the foreground, until Ctrl-C
#   sudo gs/alink_gs.sh start            # in the background (log: build/alink_gs.log)
#   sudo gs/alink_gs.sh stop
#   gs/alink_gs.sh --dry [LOG]           # print the reports for a saved log, send nothing
# gs_start.sh and gs_remote.sh run `start` for you with ALINK=1; for a
# faster reaction gs_start.sh then logs statistics every 200 ms.
#
# Each report (10 per second) carries the last statistics interval:
#   snr      best antenna's average SNR, dB (0 when no video packet came)
#   lost     packets FEC could not repair, per second
#   fec_rec  packets FEC repaired, per second
#   score    1000 + 30 * SNR (what alink_signal = snr computes on the air)
#   idr      a new code when packets were lost: the air unit sends a keyframe
# When the log stops (wfb_rx gone), reports stop and the air unit falls back.
HERE=$(cd "$(dirname "$0")" && pwd)
LOG=$HERE/build/wfb_rx.log
OUT=$HERE/build/alink_gs.log
TXPID=$HERE/build/alink_tx.pid
PYPID=$HERE/build/alink_gs.pid
KEY=${KEY:-$HERE/../../openipc/keys/gs.key}
TX=$(readlink -f "$HERE/build/wfb/wfb_tx")	# real path: /proc/<pid>/exe shows that one
PORT=5801
# Times each report is sent. The card receives no video while it sends:
# measured on the bench (ZERO 3W, 5 Mbit/s, MCS 5, 80 s each) FEC repairs per
# minute were 35 without reports, 65 / 107 / 242 with 1 / 2 / 5 copies, and
# only 5 copies lost packets. COPIES=5 is still there for a weak uplink.
COPIES=${COPIES:-2}

if [ "$1" = "--dry" ]; then
	exec python3 -I "$HERE/alink_gs.py" --dry "${2:-$LOG}"
fi
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }

stop() {
	for f in "$PYPID" "$TXPID"; do
		[ -f "$f" ] || continue
		p=$(cat "$f")
		# only our own processes: the pid may have been reused
		case "$(tr '\0' ' ' < "/proc/$p/cmdline" 2>/dev/null)" in
			*alink_gs.py*|"$TX "*) kill "$p" ;;
		esac
		rm -f "$f"
	done
}

case "$1" in
	stop) stop; echo "alink reports stopped"; exit 0 ;;
	start|"") ;;
	*) echo "usage: $0 [start|stop|--dry LOG]"; exit 1 ;;
esac
stop

IF=
for n in /sys/class/net/*; do
	[ -e "$n/phy80211" ] && [ "$(cat "$n/type")" = 803 ] && IF=$(basename "$n")
done
[ -n "$IF" ] || { echo "no monitor-mode interface: run gs/gs_start.sh first"; exit 1; }
[ -f "$LOG" ] || { echo "no $LOG: run gs/gs_start.sh first"; exit 1; }
[ -x "$TX" ] || { echo "no $TX; run gs/build.sh first"; exit 1; }
[ -r "$KEY" ] || { echo "no key $KEY"; exit 1; }

# uplink: MCS 0, FEC 1/COPIES
nohup "$TX" -K "$KEY" -i 7669206 -p 160 -u $PORT -k 1 -n "$COPIES" -M 0 -B 20 "$IF" \
	> "$HERE/build/alink_tx.log" 2>&1 &
echo $! > "$TXPID"
sleep 1
kill -0 "$(cat "$TXPID")" 2>/dev/null || { echo "wfb_tx failed:"; tail -5 "$HERE/build/alink_tx.log"; stop; exit 1; }

if [ "$1" = start ]; then
	nohup python3 -I "$HERE/alink_gs.py" --send $PORT "$LOG" > "$OUT" 2>&1 &
	echo $! > "$PYPID"
	sleep 0.5
	chmod 644 "$OUT"
	kill -0 "$(cat "$PYPID")" 2>/dev/null || { echo "failed:"; tail -5 "$OUT"; stop; exit 1; }
	echo "alink reports on $IF (radio port 160), log $OUT"
	exit 0
fi
trap stop EXIT INT TERM
echo "interface $IF, reports from $LOG to the air unit (Ctrl-C stops)"
python3 -I "$HERE/alink_gs.py" --send $PORT "$LOG"
