#!/usr/bin/env python3
"""Host test for bblog (Betaflight serial blackbox logger) and bbsend.

ptys stand in for the UART. Part 1 feeds bblog directly (split markers,
pairing with the recording, append, timeout, no DVR). Part 2 is the same
loopback as `fpv blackbox selftest` on the board: bbsend -> bblog, the
saved logs must equal what was sent, byte for byte. Part 3 is the arm
handshake with rkfpv (-P): this script plays rkfpv (its pid in the pid
file, SIGRTMIN / SIGRTMIN+1 handlers, a new file in dvr.status) and checks
the .bbl naming, that no byte is lost while bblog waits, and the .sync
offset against the time the first frame was really written.

usage: test_bblog.py <host bblog> <host bbsend>
"""
import os
import pty
import random
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import tty

HDR = b"H Product:Blackbox flight data recorder by Nicholas Sherlock\n"
END = b"E\xffEnd of log\x00"
fails = 0


def check(name, cond, detail=""):
    global fails
    if cond:
        print(f"ok: {name}")
    else:
        fails += 1
        print(f"FAIL: {name} {detail}")


def make_log(n, seed):
    r = random.Random(seed)
    body = bytes(r.choice(b"IPabcdefghijklmnopqrstuvwxyz0123456789\x01\x02\xfe") for _ in range(n))
    return HDR + b"H Data version:2\n" + body + END


def wait_for(cond, timeout=5.0):
    t = time.time() + timeout
    while time.time() < t:
        if cond():
            return True
        time.sleep(0.05)
    return cond()


def read(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except FileNotFoundError:
        return None


def status(path):
    s = read(path)
    if not s:
        return {}
    return dict(kv.split("=", 1) for kv in s.decode().split() if "=" in kv)


def send(master, data, rng):
    """Writes in small random pieces so markers get split across reads."""
    i = 0
    while i < len(data):
        k = rng.randint(1, 50)
        os.write(master, data[i:i + k])
        i += k
        if rng.random() < 0.2:
            time.sleep(0.002)


def part1(bblog, d):
    master, slave = pty.openpty()
    tty.setraw(master)
    tty.setraw(slave)
    dvr = os.path.join(d, "dvr.status")
    st = os.path.join(d, "bblog.status")
    out = os.path.join(d, "card")
    os.mkdir(out)
    with open(dvr, "w") as f:
        f.write("state=recording file=rec_0003_01.mp4 bytes=1 drops=0 free_mb=100\n")
    p = subprocess.Popen([bblog, "-d", os.ttyname(slave), "-b", "1500000", "-o", out,
                          "-s", dvr, "-S", st, "-t", "400"], stderr=subprocess.PIPE)
    rng = random.Random(7)
    try:
        time.sleep(0.3)
        l1, l2 = make_log(20000, 1), make_log(15000, 2)
        send(master, b"\x00junk before the log\xff" + l1, rng)
        f1 = os.path.join(out, "rec_0003_01.bbl")
        check("log saved under the recording's name", wait_for(lambda: read(f1) == l1),
              f"(got {len(read(f1) or b'')} bytes, want {len(l1)})")
        check("idle after the end marker", wait_for(lambda: status(st).get("state") == "idle"))

        send(master, b"noise" + l2, rng)
        check("second arm in the same segment appended", wait_for(lambda: read(f1) == l1 + l2))

        # no end marker: closed by the timeout; the next log goes to the new segment
        l3 = make_log(5000, 3)[:-len(END)]
        send(master, l3, rng)
        check("logging while data flows", wait_for(lambda: status(st).get("state") == "logging"))
        check("closed after silence", wait_for(lambda: status(st).get("state") == "idle", 3))
        check("log without end marker kept whole", read(f1) == l1 + l2 + l3)

        with open(dvr, "w") as f:
            f.write("state=recording file=rec_0004_00.ts bytes=1 drops=0 free_mb=100\n")
        # two logs back to back, the first without its end (FC reboot)
        l4, l5 = make_log(3000, 4)[:-len(END)], make_log(3000, 5)
        send(master, l4 + l5, rng)
        f2 = os.path.join(out, "rec_0004_00.bbl")
        check("new segment, new file; header without end splits logs",
              wait_for(lambda: read(f2) == l4 + l5))
        check("log count", wait_for(lambda: status(st).get("logs") == "5"), str(status(st)))

        with open(dvr, "w") as f:
            f.write("state=stopped file=- bytes=0 drops=0 free_mb=100\n")
        before = sorted(os.listdir(out))
        send(master, make_log(3000, 6)[:2000], rng)
        check("DVR stopped: log not saved",
              wait_for(lambda: status(st).get("why") == "dvr-not-recording"), str(status(st)))
        check("no new file", sorted(os.listdir(out)) == before)
        wait_for(lambda: status(st).get("state") == "idle", 3)
    finally:
        p.terminate()
        _, err = p.communicate(timeout=3)
        os.close(master)
        os.close(slave)
    check("bblog exits cleanly on TERM", p.returncode == 0, err.decode()[-500:])


def relay(src, dst, stop):
    while not stop.is_set():
        try:
            b = os.read(src, 65536)
        except OSError:
            time.sleep(0.01)
            continue
        if b:
            os.write(dst, b)


def part2(bblog, bbsend, d):
    """bbsend -> pty A -> relay -> pty B -> bblog, like the board loopback."""
    ma, sa = pty.openpty()
    mb, sb = pty.openpty()
    for fd in (ma, sa, mb, sb):
        tty.setraw(fd)
    out, ref = os.path.join(d, "loop"), os.path.join(d, "ref")
    os.mkdir(out)
    os.mkdir(ref)
    stop = threading.Event()
    t = threading.Thread(target=relay, args=(ma, mb, stop), daemon=True)
    t.start()
    log = subprocess.Popen([bblog, "-d", os.ttyname(sb), "-o", out, "-s", "-", "-S", "",
                            "-t", "300", "-n", "2"], stderr=subprocess.PIPE)
    time.sleep(0.3)
    snd = subprocess.run([bbsend, "-d", os.ttyname(sa), "-r", "0", "-n", "2", "-g", "600",
                          "-s", "200000", "-w", ref], stderr=subprocess.PIPE, timeout=30)
    check("bbsend ran", snd.returncode == 0, snd.stderr.decode())
    try:
        log.wait(timeout=10)
    except subprocess.TimeoutExpired:
        log.terminate()
    stop.set()
    err = log.communicate(timeout=3)[1].decode()
    for i in (1, 2):
        a, b = read(os.path.join(out, f"log_{i:03d}.bbl")), read(os.path.join(ref, f"ref_{i:03d}.bbl"))
        check(f"loopback log {i} byte for byte", a is not None and a == b,
              f"(saved {len(a or b'')}, sent {len(b or b'')})\n{err[-400:]}")
    check("synthetic log has a Betaflight header and end",
          (read(os.path.join(ref, "ref_001.bbl")) or b"").startswith(b"H Product:Blackbox flight data recorder")
          and (read(os.path.join(ref, "ref_001.bbl")) or b"").endswith(END))
    for fd in (ma, sa, mb, sb):
        os.close(fd)


def uvb(v):
    out = bytearray()
    while v >= 0x80:
        out.append((v & 0x7f) | 0x80)
        v >>= 7
    out.append(v)
    return bytes(out)


def mono_us():
    return time.clock_gettime_ns(time.CLOCK_MONOTONIC) // 1000


def part3(bblog, d):
    import signal
    master, slave = pty.openpty()
    tty.setraw(master)
    tty.setraw(slave)
    dvr = os.path.join(d, "dvr3.status")
    st = os.path.join(d, "bblog3.status")
    pidf = os.path.join(d, "rkfpv.pid")
    out = os.path.join(d, "card3")
    os.mkdir(out)
    with open(pidf, "w") as f:
        f.write(f"{os.getpid()}\n")

    def set_rec(name, start):
        tmp = dvr + ".tmp"
        with open(tmp, "w") as f:
            f.write(f"state=recording file={name} bytes=1 drops=0 free_mb=100 start_us={start}\n")
        os.rename(tmp, dvr)

    set_rec("rec_0007_00.mp4", 1)
    events = []
    plan = {"seg": 0, "delay": 0.05, "respond": True, "start": {}}

    def on_arm(sig, frm):
        events.append("arm")
        if not plan["respond"]:
            return
        plan["seg"] += 1
        seg, start = plan["seg"], mono_us() - 30000     # video began 30 ms before
        plan["start"][seg] = start
        threading.Timer(plan["delay"], set_rec, (f"rec_0007_{seg:02d}.mp4", start)).start()

    def on_disarm(sig, frm):
        events.append("disarm")

    old_a = signal.signal(signal.SIGRTMIN, on_arm)
    old_d = signal.signal(signal.SIGRTMIN + 1, on_disarm)
    p = subprocess.Popen([bblog, "-d", os.ttyname(slave), "-b", "1500000", "-o", out,
                          "-s", dvr, "-S", st, "-P", pidf, "-t", "400"], stderr=subprocess.PIPE)
    rng = random.Random(9)

    def flight(fc_time, frame_first, gap):
        """header, then the first I frame (time noted when written), data, end"""
        head = HDR + b"H Data version:2\nH I interval:32\n"
        iframe = b"I" + uvb(0) + uvb(fc_time) + b"\x02\x04\x06"
        body = bytes(rng.choice(b"P\x01\x02\x03abc") for _ in range(4000))
        if frame_first:
            os.write(master, head + iframe)
            t = mono_us()
        else:
            os.write(master, head)
            time.sleep(gap)
            os.write(master, iframe)
            t = mono_us()
        time.sleep(0.05)
        send(master, body, rng)
        os.write(master, END)
        return head + iframe + body + END, t

    def sync_line(path, n):
        lines = (read(path) or b"").decode().splitlines()
        if len(lines) < n:
            return {}
        return dict(kv.split("=", 1) for kv in lines[n - 1].split())

    try:
        time.sleep(0.3)
        # 1: the new file shows before the first frame arrives
        data, t_frame = flight(123456789, False, 0.2)
        f1 = os.path.join(out, "rec_0007_01.bbl")
        check("arm: rkfpv signalled", wait_for(lambda: events[:1] == ["arm"]), str(events))
        check("arm: log named after the new file, every byte", wait_for(lambda: read(f1) == data),
              f"(got {len(read(f1) or b'')} bytes, want {len(data)})")
        check("disarm signalled at the end marker", wait_for(lambda: events == ["arm", "disarm"]), str(events))
        s1 = os.path.join(out, "rec_0007_01.sync")
        wait_for(lambda: sync_line(s1, 1))
        y = sync_line(s1, 1)
        want = (t_frame - plan["start"][1]) / 1000.0
        got = float(y.get("offset_ms", "nan"))
        check("sync: first frame's FC time and iteration", y.get("fc_time_us") == "123456789"
              and y.get("loop_iteration") == "0" and y.get("log") == "1", str(y))
        check("sync: offset within 5 ms of the real write time", abs(got - want) < 5.0,
              f"(offset_ms {got}, written at {want:.1f})")
        check("status shows the offset", wait_for(lambda: "offset_ms" in status(st)), str(status(st)))

        # 2: the first frame arrives while bblog still waits (rkfpv slow)
        plan["delay"] = 0.4
        data2, t2 = flight(987654321, True, 0)
        f2 = os.path.join(out, "rec_0007_02.bbl")
        check("slow new file: no byte lost while waiting", wait_for(lambda: read(f2) == data2),
              f"(got {len(read(f2) or b'')}, want {len(data2)})")
        y = sync_line(os.path.join(out, "rec_0007_02.sync"), 1)
        want = (t2 - plan["start"][2]) / 1000.0
        check("slow new file: offset still from the real arrival",
              abs(float(y.get("offset_ms", "nan")) - want) < 5.0, f"{y} want {want:.1f}")

        # 3: rkfpv never answers: after 2 s the log goes to the file recording now
        plan["respond"] = False
        data3, _ = flight(5, True, 0)
        check("no new file in 2 s: appended to the current recording",
              wait_for(lambda: read(f2) == data2 + data3, 5),
              f"(got {len(read(f2) or b'')}, want {len(data2 + data3)})")
        check("second log of the file: log=2 in its .sync",
              wait_for(lambda: sync_line(os.path.join(out, "rec_0007_02.sync"), 2).get("log") == "2"))

        # 4: data without a header (bblog started mid-flight / a resumed
        # log): after ~1 s of steady data the FC counts as armed, not saved
        wait_for(lambda: status(st).get("state") == "idle", 3)
        del events[:]
        files = sorted(os.listdir(out))
        t_end = time.time() + 1.6
        while time.time() < t_end:
            os.write(master, bytes(rng.choice(b"P\x01\x02abc") for _ in range(600)))
            time.sleep(0.05)
        check("headless: arm signalled", wait_for(lambda: events == ["arm"], 2), str(events))
        check("headless: state=headless", status(st).get("state") == "headless", str(status(st)))
        check("headless: disarm after silence", wait_for(lambda: events == ["arm", "disarm"], 3), str(events))
        check("headless: nothing saved", sorted(os.listdir(out)) == files)
        # a short burst of noise is not an arm
        del events[:]
        os.write(master, b"noise" * 100)
        time.sleep(1.5)
        check("headless: noise is not an arm", events == [] and status(st).get("state") == "idle",
              f"{events} {status(st)}")
    finally:
        p.terminate()
        _, err = p.communicate(timeout=3)
        signal.signal(signal.SIGRTMIN, old_a)
        signal.signal(signal.SIGRTMIN + 1, old_d)
        os.close(master)
        os.close(slave)
    check("bblog -P exits cleanly", p.returncode == 0, err.decode()[-800:])
    if fails:
        print(err.decode()[-2000:])


def mav_crc(data, extra):
    crc = 0xFFFF
    for b in bytes(data) + bytes([extra]):
        t = b ^ (crc & 0xFF)
        t = (t ^ (t << 4)) & 0xFF
        crc = ((crc >> 8) ^ (t << 8) ^ (t << 3) ^ (t >> 4)) & 0xFFFF
    return crc


CRC_EXTRA = {0: 50, 1: 124, 65: 118, 147: 154, 26: 170}


def mav_frames(pkt):
    """MAVLink v1 frames in a datagram: (msgid, compid, payload, crc_ok)"""
    out, i = [], 0
    while i + 8 <= len(pkt) and pkt[i] == 0xFE:
        n = pkt[i + 1]
        fr = pkt[i:i + 8 + n]
        msgid = fr[5]
        crc = fr[6 + n] | fr[7 + n] << 8
        out.append((msgid, fr[4], fr[6:6 + n], msgid in CRC_EXTRA and crc == mav_crc(fr[1:6 + n], CRC_EXTRA[msgid])))
        i += 8 + n
    return out


def part4(bblog, d):
    """-T: the log is decoded, OSD telemetry goes out as MAVLink."""
    import importlib.util
    import socket
    import struct
    spec = importlib.util.spec_from_file_location("bbenc", os.path.join(os.path.dirname(__file__), "test_bbdec.py"))
    bbenc = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(bbenc)

    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.bind(("127.0.0.1", 0))
    rx.settimeout(0.05)
    port = rx.getsockname()[1]
    out = os.path.join(d, "p4")
    os.makedirs(out)
    master, slave = pty.openpty()
    tty.setraw(master)
    p = subprocess.Popen([bblog, "-d", os.ttyname(slave), "-b", "1500000", "-o", out, "-s", "-",
                          "-S", "", "-T", str(port), "-t", "500"], stderr=subprocess.PIPE)
    got = []

    def drain(sec):
        t = time.time() + sec
        while time.time() < t:
            try:
                got.append((time.time(), rx.recv(4096)))
            except socket.timeout:
                pass
    try:
        time.sleep(0.3)
        data, exp = bbenc.make_log(random.Random(21), frames=1500)
        rng = random.Random(5)
        i, t_end = 0, None
        while i < len(data):                     # ~2 s of flight
            k = rng.randint(200, 600)
            os.write(master, data[i:i + k])
            i += k
            drain(0.03)
        t_end = time.time()
        drain(1.0)
        frames = [(t, f) for t, pkt in got for f in mav_frames(pkt)]
        check("-T: MAVLink frames received", len(frames) > 10, f"{len(frames)}")
        check("-T: every frame from component 1 with a good CRC", frames and all(f[1] == 1 and f[3] for _, f in frames))
        hb = [(t, f) for t, f in frames if f[0] == 0]
        armed = [t for t, f in hb if f[2][6] & 0x80]
        check("-T: armed heartbeats while the log runs, about 5 per second",
              len(armed) >= 6 and all(t <= t_end + 0.2 for t in armed), f"{len(armed)}")
        check("-T: a disarmed heartbeat after the log end", hb and not hb[-1][1][2][6] & 0x80 and hb[-1][0] >= t_end - 0.1)
        # each value sent is a frame of the log at that moment (the last tick
        # comes before the last frame, so compare with the whole log)
        rows = [l.split(",")[1:] for l in exp if l[0] in "IP"]
        pairs = {(int(r[12]) * 10, int(r[13])) for r in rows}
        rssis = {int(r[14]) * 254 // 1023 for r in rows}
        sysst = [struct.unpack_from("<Hh", f[2], 14) for _, f in frames if f[0] == 1]
        check("-T: SYS_STATUS volts (mV) / amps (cA) are the log's values",
              len(sysst) > 3 and all(v in pairs for v in sysst), f"{[v for v in sysst if v not in pairs][:3]}")
        check("-T: SYS_STATUS follows the log (values change)", len(set(sysst)) > 2, f"{set(sysst)}")
        rc = [f[2][41] for _, f in frames if f[0] == 65]
        check("-T: RC_CHANNELS rssi = the log's rssi scaled to 0..254",
              len(rc) > 3 and all(r in rssis for r in rc), f"{[r for r in rc if r not in rssis][:3]}")
        bat = [struct.unpack_from("<i", f[2], 0)[0] for _, f in frames if f[0] == 147]
        check("-T: BATTERY_STATUS mAh counts up", len(bat) > 2 and bat[-1] >= bat[0] and bat[-1] > 0, f"{bat[:1]}..{bat[-1:]}")
        # SCALED_IMU: the log's accSmooth (mG) of the frame with the largest
        # magnitude since the last send, so short peaks are not lost
        accs = [tuple(int(v) for v in r[-3:]) for r in rows]
        mg = lambda a: tuple(int(round(v * 1000 / bbenc.ACC_1G)) for v in a)
        known = {mg(a) for a in accs}
        imu = [struct.unpack_from("<hhh", f[2], 4) for _, f in frames if f[0] == 26]
        check("-T: SCALED_IMU acc (mG) are the log's accSmooth values",
              len(imu) > 3 and all(v in known for v in imu), f"{[v for v in imu if v not in known][:3]}")
        peak = max(accs, key=lambda a: sum(v * v for v in a))
        check("-T: SCALED_IMU keeps the log's largest acceleration", mg(peak) in imu, f"{mg(peak)}")

        # a log bbdec cannot decode (no field definitions): no telemetry at all
        got.clear()
        send(master, make_log(3000, 9), random.Random(9))
        drain(1.2)
        check("-T: undecodable log sends nothing", not got, f"{len(got)} datagrams")
    finally:
        p.terminate()
        _, err = p.communicate(timeout=3)
        os.close(master)
        os.close(slave)
        rx.close()
    check("bblog -T exits cleanly", p.returncode == 0, err.decode()[-800:])
    check("bblog -T logged the decode result", b"decoded: " in err and b"no OSD telemetry from it" in err, err.decode()[-600:])


def part5(bblog, d):
    """-o -: no card. Nothing is saved, even with a recording named in
    dvr.status, but the log is decoded for the OSD and arm / disarm still
    reach rkfpv (S99fpv runs it this way when no card is mounted)."""
    import importlib.util
    import signal
    import socket
    spec = importlib.util.spec_from_file_location("bbenc", os.path.join(os.path.dirname(__file__), "test_bbdec.py"))
    bbenc = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(bbenc)

    w = os.path.join(d, "p5")                   # bblog's cwd too: a relative write would land here
    os.makedirs(w)
    dvr = os.path.join(w, "dvr5.status")
    st = os.path.join(w, "bblog5.status")
    pidf = os.path.join(w, "rkfpv.pid")
    with open(dvr, "w") as f:
        f.write("state=recording file=rec_0009_00.mp4 bytes=1 drops=0 free_mb=100 start_us=1\n")
    with open(pidf, "w") as f:
        f.write(f"{os.getpid()}\n")
    events = []
    old_a = signal.signal(signal.SIGRTMIN, lambda s, f: events.append("arm"))
    old_d = signal.signal(signal.SIGRTMIN + 1, lambda s, f: events.append("disarm"))
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.bind(("127.0.0.1", 0))
    rx.settimeout(0.05)
    port = rx.getsockname()[1]
    master, slave = pty.openpty()
    tty.setraw(master)
    p = subprocess.Popen([os.path.abspath(bblog), "-d", os.ttyname(slave), "-b", "1500000", "-o", "-", "-s", dvr,
                          "-S", st, "-P", pidf, "-T", str(port), "-t", "500"], cwd=w, stderr=subprocess.PIPE)
    got, mid = [], {}

    def drain(sec):
        t = time.time() + sec
        while time.time() < t:
            try:
                got.append(rx.recv(4096))
            except socket.timeout:
                pass
    try:
        time.sleep(0.3)
        data, _ = bbenc.make_log(random.Random(23), frames=1500)
        rng = random.Random(6)
        i = 0
        while i < len(data):
            k = rng.randint(200, 600)
            os.write(master, data[i:i + k])
            i += k
            drain(0.03)
            cur = status(st)                    # written once a second while the log runs
            if not mid and cur.get("state") not in (None, "idle"):
                mid.update(cur)
        drain(1.2)
    finally:
        p.terminate()
        _, err = p.communicate(timeout=3)
        os.close(master)
        os.close(slave)
        rx.close()
        signal.signal(signal.SIGRTMIN, old_a)
        signal.signal(signal.SIGRTMIN + 1, old_d)
    frames = [f for pkt in got for f in mav_frames(pkt)]
    check("-o -: OSD telemetry without a card", len(frames) > 10, f"{len(frames)}")
    check("-o -: arm and disarm still signalled", events[:2] == ["arm", "disarm"], f"{events}")
    check("-o -: status says not saved, no card",
          mid.get("state") == "not-saved" and mid.get("why") == "no-card" and mid.get("file") == "-", f"{mid}")
    extra = sorted(set(os.listdir(w)) - {"dvr5.status", "bblog5.status", "rkfpv.pid"})
    check("-o -: no file written", not extra, f"{extra}")
    check("bblog -o - exits cleanly", p.returncode == 0, err.decode()[-800:])
    check("bblog -o - says so", b"no card: logs not saved, decoded for the OSD" in err, err.decode()[-400:])


def main():
    bblog, bbsend = sys.argv[1], sys.argv[2]
    d = tempfile.mkdtemp(prefix="bblog")
    try:
        part1(bblog, d)
        part2(bblog, bbsend, d)
        part3(bblog, d)
        part4(bblog, d)
        part5(bblog, d)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        print(f"{fails} bblog test(s) FAILED")
        sys.exit(1)
    print("all bblog tests passed")


if __name__ == "__main__":
    main()
