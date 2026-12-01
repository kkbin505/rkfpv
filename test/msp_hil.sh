#!/bin/sh
# mspbridge UART loop test on a board over ADB, no flight controller.
# mspsim plays Betaflight; every byte between it and mspbridge crosses the
# board's real UARTs. Two ways to jumper them (MSP_WIRING):
#   loop  (default) TX3 -> RX3 and TX4 -> RX4: mspsim relays the bridge's
#         requests out of ttyS3 and back, its replies out of ttyS4 and back;
#         mspbridge itself is on a pty
#   cross TX3 -> RX4 and TX4 -> RX3: mspbridge on ttyS3, mspsim on ttyS4,
#         exactly like with a flight controller
# The board sends the MAVLink to this PC over the USB network and the PC
# connects to tcp://10.0.0.1:5761 like Betaflight Configurator, so the whole
# path is checked (test/test_mspbridge.py --adb):
#   values, mode and arming changes -> MAVLink (and rkfpv's telem.c decode)
#   Configurator forward: MSP round trip, CLI, second client refused
#   FC silent -> MAVLink stops; back -> box ids asked again
#   at 115200, 230400 and 921600 baud (MSP_BAUDS=... to change)
#
#   make build/mspbridge build/mspsim build-host/test_telem && test/msp_hil.sh [adb serial]
#
# Board in debug mode (USB to this PC, http://10.0.0.1/ reachable). Nothing
# may hold ttyS3 / ttyS4 (the board's own mavbridge / mspbridge / bblog).
# The test copies run from /tmp and are removed afterwards; no setting is
# changed.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
ADB="adb${1:+ -s $1}"
for b in mspbridge mspsim; do
	[ -f "$HERE/build/$b" ] || { echo "missing build/$b: make build/mspbridge build/mspsim" >&2; exit 1; }
done
$ADB get-state > /dev/null
for u in ttyS3 ttyS4; do
	$ADB shell "[ -c /dev/$u ]" || { echo "no /dev/$u on the board" >&2; exit 1; }
done
held=$($ADB shell 'for p in /proc/[0-9]*; do
	for f in $p/fd/*; do
		case "$(readlink $f 2>/dev/null)" in /dev/ttyS3|/dev/ttyS4)
			echo "$(cat $p/comm) (pid ${p#/proc/}) holds $(readlink $f)" ;; esac
	done
done' | tr -d '\r')
if [ -n "$held" ]; then
	echo "$held" >&2
	echo "stop it first (fpv preview off stops mavbridge / mspbridge; blackbox off for bblog)" >&2
	exit 1
fi
ping -c 1 -W 2 10.0.0.1 > /dev/null || { echo "10.0.0.1 not reachable: is the board in debug mode on this PC's USB?" >&2; exit 1; }

$ADB push "$HERE/build/mspbridge" /tmp/hil-mspbridge > /dev/null
$ADB push "$HERE/build/mspsim" /tmp/hil-mspsim > /dev/null
$ADB shell 'chmod 755 /tmp/hil-mspbridge /tmp/hil-mspsim'
cleanup() {
	$ADB shell 'for n in mspbridge mspsim; do start-stop-daemon -K -q -p /tmp/hil-$n.pid; done
		rm -f /tmp/hil-mspbridge /tmp/hil-mspsim /tmp/hil-*.pid /tmp/hil-*.log /tmp/hil-msp.state* /tmp/hil-uart' || true
}
trap cleanup EXIT
telem=
[ -x "$HERE/build-host/test_telem" ] && telem="--telem $HERE/build-host/test_telem"
python3 -I "$HERE/test/test_mspbridge.py" --adb "${1:-}" --bauds "${MSP_BAUDS:-115200,230400,921600}" \
	--wiring "${MSP_WIRING:-loop}" $telem
