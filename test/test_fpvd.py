#!/usr/bin/env python3
"""Tests for fpvd against the real files/fpv on a scratch FPV_ROOT.

The reply cache's 30 s lifetime (CACHE_TTL_MS) is not waited for here.

    python3 -I test/test_fpvd.py build-host/fpvd files/fpv
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

FPVD, FPV = sys.argv[1], os.path.abspath(sys.argv[2])
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 27000 + os.getpid() % 1000
RADIO, REPLY = PORT + 1000, PORT + 2000     # -r: radio socket, fixed reply address

passed = failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("ok  ", name)
    else:
        failed += 1
        print("FAIL", name, detail)


def request(sock, rid, line, drop=(), to=None, send=None):
    """send one request, collect chunks; `drop` = seq numbers to ignore
    (simulated radio loss), so the caller can retry with the same id.
    `to`/`send`: radio path = send from another socket to the radio port,
    replies come to `sock` bound on the reply address."""
    (send or sock).sendto(f"FPV1 {rid} {line}".encode(), ("127.0.0.1", to or PORT))
    parts, total = {}, None
    deadline = time.time() + 5
    while time.time() < deadline:
        sock.settimeout(max(0.05, deadline - time.time()))
        try:
            data, _ = sock.recvfrom(65535)
        except socket.timeout:
            break
        head, _, body = data.partition(b"\n")
        magic, got_id, frac = head.decode().split(" ")
        if magic != "FPV1" or got_id != rid:
            continue
        seq, total = map(int, frac.split("/"))
        if seq in drop:
            continue
        parts[seq] = body
        if len(parts) == total:
            break
    if total is None or len(parts) != total:
        return None, parts, total
    return json.loads(b"".join(parts[i] for i in range(1, total + 1))), parts, total


def main():
    root = tempfile.mkdtemp()
    try:
        os.makedirs(f"{root}/etc/fpv/defaults")
        os.makedirs(f"{root}/userdata/log")
        for f in ("rkfpv.conf", "wfb.yaml"):
            shutil.copy(f"{REPO}/files/{f}", f"{root}/etc/")
        # fake fpv that counts executions, then runs the real one
        counter = f"{root}/count"
        wrapper = f"{root}/fpv"
        with open(wrapper, "w") as w:
            w.write(f"#!/bin/sh\necho x >> {counter}\nexec sh {FPV} \"$@\"\n")
        os.chmod(wrapper, 0o755)
        env = dict(os.environ, FPV_ROOT=root)
        d = subprocess.Popen([FPVD, "-p", str(PORT), "-b", "127.0.0.1", "-f", wrapper,
                              "-r", f"{RADIO}:127.0.0.1:{REPLY}"],
                             env=env, stderr=subprocess.PIPE)
        time.sleep(0.4)
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        runs = lambda: open(counter).read().count("x") if os.path.exists(counter) else 0

        r, _, _ = request(s, "p1", "ping")
        check("ping", r == {"ok": True, "pong": True}, r)
        check("ping does not run fpv", runs() == 0)

        r, _, _ = request(s, "g1", "get bitrate")
        check("get bitrate", r and r["values"] == {"bitrate": "3500"}, r)

        r, parts, total = request(s, "s1", "schema")
        check("schema arrives in several chunks", total and total > 1, total)
        check("schema reassembles to JSON", r and len(r["params"]) >= 20, r and len(r["params"]))
        check("chunks fit a radio packet", all(len(p) <= 1200 for p in parts.values()))

        r, _, _ = request(s, "w1", "set bitrate 4200 mcs_index 3")
        check("set", r and r["ok"] and [x["key"] for x in r["results"]] == ["bitrate", "mcs_index"], r)
        n = runs()
        r2, _, _ = request(s, "w1", "set bitrate 4200 mcs_index 3")
        check("repeated id answered from cache", r2 == r and runs() == n, (runs(), n))
        r, _, _ = request(s, "g2", "get bitrate mcs_index")
        check("value written", r and r["values"] == {"bitrate": "4200", "mcs_index": "3"}, r)

        # lost chunk -> retry with the same id -> complete, fpv not re-run
        n = runs()
        r, parts, total = request(s, "s2", "schema", drop=(2,))
        check("lost chunk leaves reply incomplete", r is None and total and 2 not in parts)
        r, _, _ = request(s, "s2", "schema")
        check("retry completes from cache", r and r["ok"] and runs() == n + 1, runs() - n)

        r, _, _ = request(s, "d1", "dvr status")
        check("dvr allowed over fpvd", r and r.get("ok") and "state" in r, r)
        r, _, _ = request(s, "d2", "dvr delete ../../etc/rkfpv.conf")
        check("dvr path delete rejected", r and r["ok"] is False, r)

        # a reused id with another command is a new request, not a cache hit
        n = runs()
        r, _, _ = request(s, "w1", "get bitrate")
        check("same id, other command: runs", r and r.get("values") == {"bitrate": "4200"} and runs() == n + 1,
              (r, runs() - n))

        # long values and paths: the web page's OSD tab and IQ switch
        layout = ("mode:1:30:44,armed:1:25:81,rec:1:457:44,timer:1:908:44,temp:1:898:81,battery:1:25:919,"
                  "mah:1:25:883,video:1:833:847,uplink:1:833:883,lq:1:908:919,cross:1:500:500")
        check("layout is longer than the old 64-char limit", len(layout) > 150)
        r, _, _ = request(s, "o1", f"set osd_layout {layout}")
        check("set osd_layout (long value)", r and r["ok"], r)
        r, _, _ = request(s, "o2", "get osd_layout")
        check("osd_layout written", r and r["values"] == {"osd_layout": layout}, r)
        r, _, _ = request(s, "q1", "set iq_dir /userdata/iq")
        check("set iq_dir to a path", r and r["ok"], r)
        r, _, _ = request(s, "q2", "get iq_dir")
        check("iq_dir written", r and r["values"] == {"iq_dir": "/userdata/iq"}, r)
        r, _, _ = request(s, "q3", "set iq_dir /oem/usr/share/iqfiles")
        check("set iq_dir back to stock", r and r["ok"], r)
        n = runs()
        r, _, _ = request(s, "b1", "blackbox selftest")
        check("blackbox selftest refused", r and r["ok"] is False and "not allowed" in r["error"] and runs() == n, r)
        r, _, _ = request(s, "j1", "dvr --json format --yes")
        check("client's own --json refused", r and r["ok"] is False and runs() == n, r)

        r, _, _ = request(s, "e1", "set bitrate 999999")
        check("fpv error passed through", r and r["ok"] is False and "range" in r["error"], r)
        r, _, _ = request(s, "h1", "hotspot status")
        check("hotspot allowed over fpvd", r and "not allowed" not in r.get("error", ""), r)
        r, _, _ = request(s, "h2", "preview status")
        check("preview allowed over fpvd", r and "not allowed" not in r.get("error", ""), r)
        r, _, _ = request(s, "e2", "sh -c reboot")
        check("non-fpv command refused", r and r["ok"] is False and "not allowed" in r["error"], r)
        n = runs()
        for i, bad in enumerate(["get $(reboot)", "get `id`", "set bitrate 1;reboot", "get a|b", "log ../../etc/x"]):
            r, _, _ = request(s, f"x{i}", bad)
            check(f"rejected: {bad}", r and r["ok"] is False and "invalid" in r["error"], r)
        check("rejected requests never ran fpv", runs() == n)

        # radio path: requests from wfb_rx (any port), replies to the fixed address
        up = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        down = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        down.bind(("127.0.0.1", REPLY))
        radio = lambda rid, line, **k: request(down, rid, line, to=RADIO, send=up, **k)
        r, _, _ = radio("r1", "ping")
        check("radio: ping answered at the reply address", r == {"ok": True, "pong": True}, r)
        up.settimeout(0.3)
        try:
            up.recvfrom(100)
            check("radio: nothing sent back to the sender", False)
        except socket.timeout:
            check("radio: nothing sent back to the sender", True)
        r, _, _ = radio("r2", "set txpower_8812cu 30")
        check("radio: set", r and r["ok"], r)
        r, _, _ = radio("r3", "get txpower_8812cu")
        check("radio: get", r and r["values"] == {"txpower_8812cu": "30"}, r)
        r, _, _ = radio("r4", "schema")
        check("radio: multi-chunk reply", r and r["ok"] and len(r["params"]) >= 20)
        for i, cmd in enumerate(["dvr status", "dvr list", "dvr", "iq status", "iq list", "blackbox status",
                                 "blackbox", "version", "log fpv 5"]):
            r, _, _ = radio(f"ra{i}", cmd)
            check(f"radio: allowed {cmd}", r and "radio" not in r.get("error", ""), r)
        n = runs()
        for i, cmd in enumerate(["mode debug", "hotspot on", "reset", "preview on", "plugins list",
                                 "dvr format --yes", "dvr delete rec_0001_00.mp4", "dvr delete-all",
                                 "dvr device", "iq install a.json 0123", "iq rollback a.json", "iq copy-stock",
                                 "iq history", "blackbox selftest", "hotspot status", "dvr --json format"]):
            r, _, _ = radio(f"rb{i}", cmd)
            check(f"radio: refused {cmd}", r and r["ok"] is False and "radio" in r["error"], r)
        check("radio: refused commands never ran fpv", runs() == n)
        # fpv's own radio rules (files/fpv radio_denied): fpvd marks radio
        # requests with FPV_ORIGIN=radio, and only those
        r, _, _ = radio("rc1", "set channel 149")
        check("radio: link settings refused by fpv", r and r["ok"] is False and "radio link" in r["error"], r)
        r, _, _ = request(s, "uc1", "set hotspot_pass Secret_99x")
        check("USB socket: same rules as before (hotspot_pass set)", r and r["ok"], r)
        r, _, _ = radio("rc2", "get hotspot_pass")
        check("radio: hotspot password reads back empty", r and r["values"] == {"hotspot_pass": ""}, r)
        r, _, _ = request(s, "uc2", "get hotspot_pass")
        check("USB socket: hotspot password readable", r and r["values"] == {"hotspot_pass": "Secret_99x"}, r)
        r, _, _ = radio("rc3", "set txpower_8812cu 63")
        check("radio: TX power above the default refused", r and r["ok"] is False and "at most 40" in r["error"], r)
        r, _, _ = request(s, "rb0", "hotspot status")
        check("same id on the USB socket is a separate request",
              r and "not allowed" not in r.get("error", "") and "radio" not in r.get("error", ""), r)

        s.sendto(b"HELLO", ("127.0.0.1", PORT))
        s.sendto(b"FPV1 bad/id get", ("127.0.0.1", PORT))
        s.settimeout(0.3)
        try:
            s.recvfrom(100)
            check("garbage ignored", False)
        except socket.timeout:
            check("garbage ignored", True)
        r, _, _ = request(s, "after", "ping")
        check("still alive after garbage", r == {"ok": True, "pong": True})

        d.terminate()
        _, err = d.communicate(timeout=5)
        check("clean exit, no sanitizer report", d.returncode == 0 and b"ERROR" not in err, err[-500:])

        # hotspot rule (as in dvrhttpd): a fake fpv that only says ok, so
        # dvr format / mode fpv never touch anything. The same fpvd on
        # loopback (counts as the cable) runs them; with -W (every client is
        # a hotspot client) they are refused before fpv runs.
        fake = f"{root}/fake_fpv"
        with open(fake, "w") as w:
            w.write(f'#!/bin/sh\necho "$*" >> {root}/fake_runs\necho \'{{"ok":true}}\'\n')
        os.chmod(fake, 0o755)
        fake_runs = lambda: open(f"{root}/fake_runs").read().splitlines() if os.path.exists(f"{root}/fake_runs") else []
        for hot in (False, True):
            d = subprocess.Popen([FPVD, "-p", str(PORT), "-b", "127.0.0.1", "-f", fake] + (["-W"] if hot else []),
                                 env=env, stderr=subprocess.PIPE)
            time.sleep(0.4)
            who = "hotspot" if hot else "cable"
            for i, cmd in enumerate(("dvr format --yes", "mode fpv")):
                before = len(fake_runs())
                r, _, _ = request(s, f"h{int(hot)}{i}", cmd)
                ran = len(fake_runs()) > before
                if hot:
                    check(f"{who}: refused {cmd}", r and r["ok"] is False and "USB cable" in r["error"] and not ran, r)
                else:
                    check(f"{who}: runs {cmd}", r == {"ok": True} and ran, r)
            for i, cmd in enumerate(("get bitrate", "mode debug", "dvr list", "reset")):
                r, _, _ = request(s, f"a{int(hot)}{i}", cmd)
                check(f"{who}: runs {cmd}", r == {"ok": True}, r)
            d.terminate()
            _, err = d.communicate(timeout=5)
            check(f"{who}: clean exit", d.returncode == 0 and b"ERROR" not in err, err[-500:])
    finally:
        shutil.rmtree(root)
    print(f"{passed}/{passed + failed} passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
