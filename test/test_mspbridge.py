#!/usr/bin/env python3
"""mspbridge test: mspsim plays a Betaflight FC, mspbridge polls it over MSP,
we check the MAVLink it sends and its TCP forward (Betaflight Configurator).

  host (make test): a pty stands in for the UART
    test_mspbridge.py build-host/mspbridge build-host/mspsim [--telem build-host/test_telem]
  board (test/msp_hil.sh): over adb, through the board's real UARTs; the
  board sends the MAVLink to this PC over the USB network and we connect to
  tcp://10.0.0.1:5761 like the Configurator does
    test_mspbridge.py --adb [serial] [--bauds 115200,230400,921600] [--wiring loop|cross]
      loop:  ttyS3 and ttyS4 each TX -> own RX; mspsim relays every byte
             through them (bridge -> ttyS3 -> sim, sim -> ttyS4 -> bridge),
             mspbridge itself is on a pty
      cross: TX3 -> RX4, TX4 -> RX3; mspbridge on ttyS3, mspsim on ttyS4
"""
import argparse
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time

CRC_EXTRA = {0: 50, 1: 124, 35: 244, 147: 154}
fails = 0


def ok(name):
    print(f"ok   {name}")


def bad(name):
    global fails
    fails += 1
    print(f"FAIL {name}")


def check(cond, name):
    ok(name) if cond else bad(name)
    return cond


def crc_x25(data):
    crc = 0xFFFF
    for b in data:
        t = b ^ (crc & 0xFF)
        t = (t ^ (t << 4)) & 0xFF
        crc = ((crc >> 8) ^ (t << 8) ^ (t << 3) ^ (t >> 4)) & 0xFFFF
    return crc


def decode(dgram):
    """MAVLink v1 frames of one datagram -> {msgid: payload}; None if any
    frame is broken or has a bad CRC."""
    out, i = {}, 0
    while i < len(dgram):
        if dgram[i] != 0xFE or i + 8 > len(dgram):
            return None
        n = dgram[i + 1]
        f = dgram[i:i + 8 + n]
        if len(f) != 8 + n:
            return None
        mid = f[5]
        crc = crc_x25(f[1:6 + n] + bytes([CRC_EXTRA.get(mid, 0)]))
        if crc != struct.unpack_from("<H", f, 6 + n)[0] or f[3] != 1 or f[4] != 1:
            return None
        out[mid] = f[6:6 + n]
        i += 8 + n
    return out


def view(m):
    """the values rkfpv's telem.c reads"""
    v = {}
    if 0 in m:
        cm, typ, ap, base, status = struct.unpack_from("<IBBBB", m[0])
        v.update(mode=cm, type=typ, autopilot=ap, armed=bool(base & 0x80),
                 stab=bool(base & 0x10), status=status)
    if 1 in m:
        v["mv"], v["ca"] = struct.unpack_from("<Hh", m[1], 14)
        v["rem"] = struct.unpack_from("<b", m[1], 30)[0]
    if 147 in m:
        v["mah"] = struct.unpack_from("<i", m[147], 0)[0]
    if 35 in m:
        v["rssi"] = m[35][21]
    return v


class Local:
    """mspsim on a pty, everything on this PC"""
    host = "127.0.0.1"
    tcp_port = 25761

    def __init__(self, bridge, sim):
        self.bridge_exe, self.sim_exe = bridge, sim
        self.t = tempfile.mkdtemp()
        self.uart = os.path.join(self.t, "uart")
        self.state = os.path.join(self.t, "state")
        self.simlog = os.path.join(self.t, "sim.log")
        self.blog = os.path.join(self.t, "bridge.log")
        self.sim = self.br = None

    def me(self):
        return "127.0.0.1"

    def set_state(self, s):
        with open(self.state + ".new", "w") as f:
            f.write(s + "\n")
        os.replace(self.state + ".new", self.state)

    def start(self, baud, out, copy):
        self.sim = subprocess.Popen([self.sim_exe, "-p", self.uart, "-f", self.state],
                                    stdout=open(self.simlog, "w"), stderr=subprocess.STDOUT)
        for _ in range(50):
            if os.path.exists(self.uart):
                break
            time.sleep(0.05)
        self.br = subprocess.Popen([self.bridge_exe, "-d", self.uart, "-o", out, "-c", copy,
                                    "-l", str(self.tcp_port)],
                                   stderr=open(self.blog, "w"))

    def stop(self):
        for p in (self.br, self.sim):
            if p:
                p.terminate()
                try:
                    p.wait(3)
                except subprocess.TimeoutExpired:
                    p.kill()
        self.br = self.sim = None

    def sim_log(self):
        return open(self.simlog).read()

    def bridge_log(self):
        return open(self.blog).read()

    def bridge_alive(self):
        return self.br.poll() is None


class Adb:
    """on the board, through ttyS3 / ttyS4 (see --wiring)"""
    host = "10.0.0.1"
    tcp_port = 5761

    def __init__(self, serial, wiring):
        self.adb = ["adb"] + (["-s", serial] if serial else [])
        self.wiring = wiring

    def sh(self, cmd):
        return subprocess.run(self.adb + ["shell", cmd], capture_output=True, text=True,
                              timeout=20).stdout.replace("\r", "")

    def me(self):
        """this PC's address on the board's USB network"""
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect((self.host, 9))
        a = s.getsockname()[0]
        s.close()
        return a

    def set_state(self, s):
        self.sh(f"echo '{s}' > /tmp/hil-msp.state.new && mv /tmp/hil-msp.state.new /tmp/hil-msp.state")

    def daemon(self, name, cmd):
        self.sh(f"start-stop-daemon -S -b -m -p /tmp/hil-{name}.pid -x /bin/sh -- -c "
                f"'exec {cmd} > /tmp/hil-{name}.log 2>&1'")

    def start(self, baud, out, copy):
        if self.wiring == "cross":
            sim, uart = "-d /dev/ttyS4", "/dev/ttyS3"
        else:
            sim, uart = "-p /tmp/hil-uart -u /dev/ttyS3 -r /dev/ttyS4", "/tmp/hil-uart"
        self.daemon("mspsim", f"/tmp/hil-mspsim {sim} -b {baud} -f /tmp/hil-msp.state")
        time.sleep(0.3)
        self.daemon("mspbridge", f"/tmp/hil-mspbridge -d {uart} -b {baud} -o {out} -c {copy} "
                                 f"-l {self.tcp_port}")
        time.sleep(0.5)

    def stop(self):
        for n in ("mspbridge", "mspsim"):
            self.sh(f"start-stop-daemon -K -q -p /tmp/hil-{n}.pid; rm -f /tmp/hil-{n}.pid")
        time.sleep(0.3)

    def sim_log(self):
        return self.sh("cat /tmp/hil-mspsim.log")

    def bridge_log(self):
        return self.sh("cat /tmp/hil-mspbridge.log")

    def bridge_alive(self):
        return self.sh("kill -0 $(cat /tmp/hil-mspbridge.pid) 2>/dev/null && echo up").strip() == "up"


class Rx:
    def __init__(self, port):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(("0.0.0.0", port))
        self.bad = 0
        self.raw = []           # last datagrams as received, for telem_check

    def drain(self):
        self.s.setblocking(False)
        try:
            while True:
                self.s.recv(4096)
        except BlockingIOError:
            pass
        self.s.setblocking(True)

    def next(self, timeout):
        self.s.settimeout(timeout)
        try:
            d = self.s.recv(4096)
        except socket.timeout:
            return None
        self.raw = self.raw[-9:] + [d]
        m = decode(d)
        if m is None:
            self.bad += 1
            return {}
        return view(m)

    def wait(self, pred, timeout):
        """first datagram matching pred within timeout: (seconds, view) or (None, last)"""
        t0, last = time.time(), None
        while time.time() - t0 < timeout:
            v = self.next(max(0.05, timeout - (time.time() - t0)))
            if v is None:
                break
            last = v
            if pred(v):
                return time.time() - t0, v
        return None, last

    def quiet(self, secs):
        """True if nothing arrives for secs"""
        return self.next(secs) is None


TELEM = None   # build-host/test_telem: rkfpv's own decoder (src/telem.c)


def telem_check(dgrams, want, name):
    """feed datagrams through src/telem.c, compare what the OSD would show"""
    if not TELEM:
        return
    with tempfile.NamedTemporaryFile(delete=False) as f:
        for i, d in enumerate(dgrams):
            f.write(struct.pack("<IH", 1000 + 200 * i, len(d)) + d)
    out = subprocess.run([TELEM, f.name], capture_output=True, text=True).stdout.strip()
    os.unlink(f.name)
    got = dict(kv.split("=", 1) for kv in out.split())
    diff = {k: (got.get(k), w) for k, w in want.items() if got.get(k) != w}
    check(not diff, f"{name}: rkfpv's telem.c decodes it ({out if diff else 'as expected'})")


def values(baud, r, rx, out_rx, slack):
    """steps 1-3: values and mode changes arrive"""
    tag = f"@{baud}"
    r.set_state("armed=0 mode=acro fs=0 cv=1680 ca=0 mah=0 rssi=1023 cap=1500 cells=4")
    _, v = rx.wait(lambda v: "rssi" in v and "mode" in v and v["rem"] != -1, 3 + slack)
    check(v and v.get("autopilot") == 0 and v.get("type") == 2 and not v["armed"]
          and v["mode"] == 1 and v["status"] == 3,
          f"{tag} HEARTBEAT: generic quad, disarmed, ACRO, standby ({v})")
    check(v and v.get("mv") == 16800 and v.get("ca") == 0 and v.get("rem") == 100
          and v.get("mah") == 0 and v.get("rssi") == 254,
          f"{tag} SYS_STATUS / BATTERY_STATUS / RC_CHANNELS_RAW: 16.8 V, 0 A, 100 %, 0 mAh, rssi 254")
    dt, _ = out_rx.wait(lambda v: "mode" in v, 2)
    check(dt is not None, f"{tag} the same stream goes to -o (wfb_tx -p 16)")

    t = time.time()
    r.set_state("armed=1 mode=angle fs=0 cv=1532 ca=2345 mah=750 rssi=512 cap=1500 cells=4")
    t_set = time.time() - t
    want = dict(armed=True, mode=0, stab=True, status=4, mv=15320, ca=2345, rem=50, mah=750, rssi=127)
    dt, v = rx.wait(lambda v: all(v.get(k) == w for k, w in want.items()), 2 + slack)
    check(dt is not None, f"{tag} armed + ANGLE + 15.32 V 23.45 A 750/1500 mAh rssi 512 -> "
                          f"STABILIZE, 50 %, rssi 127 in {round(dt + t_set, 2) if dt is not None else None} s ({v})")
    check(dt is not None and dt <= 1.0 + slack, f"{tag} change shows within one poll period + {slack} s")
    telem_check(rx.raw[-2:], {"mode": "STABILIZE", "armed": "1", "volts": "15.32", "amps": "23.45",
                              "remaining": "50", "mah": "750", "rc_rssi": "127", "bad": "0",
                              "autopilot": "0", "type": "2"}, tag)

    r.set_state("armed=1 mode=rescue fs=1 cv=1500 ca=100 mah=1600 rssi=0 cap=1500 cells=4")
    dt, v = rx.wait(lambda v: v.get("mode") == 6 and v.get("status") == 5 and v.get("rem") == 0
                    and v.get("rssi") == 0, 2 + slack)
    check(dt is not None, f"{tag} GPS rescue -> RTL, failsafe -> CRITICAL, over capacity -> 0 % ({v})")

    r.set_state("armed=0 mode=horizon fs=0 cv=1680 ca=-50 mah=10 rssi=1023 cap=0 cells=4")
    dt, v = rx.wait(lambda v: v.get("stab") and v.get("mode") == 0 and v.get("rem") == -1
                    and v.get("ca") == -50 and not v.get("armed"), 2 + slack)
    check(dt is not None, f"{tag} HORIZON -> STABILIZE, no capacity -> remaining unknown, "
                          f"negative current kept ({v})")


def msp_req(cmd):
    return bytes([ord("$"), ord("M"), ord("<"), 0, cmd, cmd])


def read_until(s, want, timeout):
    s.settimeout(0.2)
    buf, t0 = b"", time.time()
    while time.time() - t0 < timeout and want not in buf:
        try:
            d = s.recv(4096)
            if not d:
                break
            buf += d
        except socket.timeout:
            pass
    return buf


def forward(r, rx, slack):
    """step 4: Configurator over TCP"""
    rx.wait(lambda v: "mode" in v, 2 + slack)
    c = socket.create_connection((r.host, r.tcp_port), timeout=3)
    time.sleep(0.4 + slack)
    rx.drain()
    check(rx.quiet(1.0), "client connected: polling paused, no MAVLink")

    c.sendall(msp_req(1))
    want = bytes([ord("$"), ord("M"), ord(">"), 3, 1, 0, 1, 46])
    got = read_until(c, want, 2 + slack)
    ck = 3 ^ 1 ^ 0 ^ 1 ^ 46
    check(want + bytes([ck]) in got, f"MSP_API_VERSION round trip through the forward ({got[:24]!r})")

    c.sendall(b"#")
    got = read_until(c, b"\r\n# ", 2 + slack)
    check(b"Entering CLI Mode" in got, "CLI: '#' enters the CLI")
    c.sendall(b"status\r")
    got = read_until(c, b"mspsim", 2 + slack)
    check(b"MCU STM32F7X2" in got, "CLI: 'status' answered")
    c.sendall(b"exit\r")
    got = read_until(c, b"Leaving", 2 + slack)
    check(b"Leaving CLI" in got, "CLI: 'exit'")

    c2 = socket.create_connection((r.host, r.tcp_port), timeout=3)
    c2.settimeout(2)
    try:
        closed = c2.recv(16) == b""
    except (socket.timeout, ConnectionResetError):
        closed = False
    c2.close()
    check(closed, "a second client is refused (closed at once)")

    c.sendall(msp_req(1))
    check(want in read_until(c, want, 2 + slack), "first client still works after the refusal")
    c.close()
    dt, _ = rx.wait(lambda v: "mode" in v, 2 + slack)
    check(dt is not None, f"client gone: MAVLink again after {dt and round(dt, 2)} s")


def lost(r, rx, slack):
    """step 5: FC unplugged and back"""
    n0 = r.sim_log().count("req boxids")
    r.set_state("silent=1")
    t0 = time.time()
    while time.time() - t0 < 6 + slack and not rx.quiet(1.0):
        pass
    gone = time.time() - t0
    check(gone < 5 + slack, f"FC silent: MAVLink stops after {gone:.1f} s (no stale values)")
    r.set_state("silent=0 armed=0 mode=acro fs=0 cv=1680 ca=0 mah=0 rssi=1023 cap=1500 cells=4")
    dt, _ = rx.wait(lambda v: "mode" in v, 3 + slack)
    check(dt is not None, f"FC back: MAVLink again after {dt and round(dt, 2)} s")
    check(r.sim_log().count("req boxids") > n0, "box ids asked for again")


def oldfw(r, rx, slack):
    r.set_state("oldfw=1 armed=1 mode=angle fs=0 cv=1680 ca=0 mah=0 rssi=1023 cap=1500 cells=4")
    dt, v = rx.wait(lambda v: v.get("armed") and v.get("mode") == 0, 3 + slack)
    check(dt is not None and "using MSP_STATUS" in r.bridge_log(),
          f"firmware without MSP_STATUS_EX: falls back to MSP_STATUS ({v})")
    r.set_state("oldfw=0")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bridge", nargs="?")
    ap.add_argument("sim", nargs="?")
    ap.add_argument("--adb", nargs="?", const="", default=None, metavar="SERIAL")
    ap.add_argument("--bauds", default="115200")
    ap.add_argument("--telem", help="build-host/test_telem: also decode with src/telem.c")
    ap.add_argument("--wiring", choices=("loop", "cross"), default="loop")
    a = ap.parse_args()
    global TELEM
    TELEM = a.telem
    if a.adb is not None:
        r, slack = Adb(a.adb or None, a.wiring), 0.5
    else:
        r, slack = Local(a.bridge, a.sim), 0.0
    me = r.me()
    rx, out_rx = Rx(25560), Rx(25551)
    bauds = [int(b) for b in a.bauds.split(",")]
    try:
        for i, baud in enumerate(bauds):
            r.set_state("silent=0 oldfw=0")
            r.start(baud, f"{me}:25551", f"{me}:25560")
            values(baud, r, rx, out_rx, slack)
            if i == 0:
                forward(r, rx, slack)
                lost(r, rx, slack)
                oldfw(r, rx, slack)
            check(r.bridge_alive(), f"@{baud} mspbridge still running")
            r.stop()
    finally:
        r.stop()
    check(rx.bad == 0, f"every datagram whole MAVLink with good CRCs ({rx.bad} bad)")
    if fails:
        print("--- mspbridge log\n" + r.bridge_log() + "--- mspsim log\n" + r.sim_log())
    print(f"mspbridge: {'all passed' if not fails else f'{fails} FAILED'}")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
