#!/usr/bin/env python3
"""Adaptive link test run from the Linux PC ground station.

    sudo ALINK=1 gs/gs_start.sh          # video + link reports (gs/alink_gs.sh)
    sudo gs/gs_remote.sh                 # fpv commands over the radio
    gs/alink_run.py --enable             # link_control = alink on the air unit, then record
    gs/alink_run.py --secs 600 --restore # 10 minutes, then link_control back as it was

Every --every seconds it writes one row: what the ground sees (SNR, lost,
FEC repairs, from gs/alink_gs.sh's log) next to what the air unit runs
(MCS, FEC, kbit/s, from `fpv status` over the radio). Walk or fly away and
back while it runs. At the end it pulls the air unit's alink switch lines
from `fpv log rkfpv` and prints a summary per MCS. The rows go to
gs/build/alink_run-<time>.csv.

No sudo needed. Do not run gs/fpv_air.py at the same time (one client on
the reply port).
"""
import argparse
import csv
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "configurator"))
GS_LOG = os.path.join(HERE, "build", "alink_gs.log")
STALE_S = 3.0


# ---- parsing (no I/O, tested by test/test_alink_gs.py) ------------------

def parse_ground(line):
    """A line of alink_gs.log: 'HH:MM:SS ts:score:score:fec:lost:rssi:snr:ants:...'."""
    f = line.strip().split(" ", 1)
    if len(f) != 2:
        return None
    m = f[1].split(":")
    if len(m) < 8:
        return None
    try:
        return {"fec_rec": int(m[3]), "lost": int(m[4]), "rssi": int(m[5]),
                "snr": int(m[6]), "ants": int(m[7])}
    except ValueError:
        return None


def parse_status(r):
    """`fpv status --json`: MCS and FEC from wfb_tx, kbit/s from rkfpv's stats."""
    out = {"mcs": None, "fec_k": None, "fec_n": None, "kbps": None}
    m = re.search(r"mcs_index=(\d+)", r.get("radio", ""))
    if m:
        out["mcs"] = int(m.group(1))
    k = re.search(r"\bk=(\d+)", r.get("fec", ""))
    n = re.search(r"\bn=(\d+)", r.get("fec", ""))
    if k and n:
        out["fec_k"], out["fec_n"] = int(k.group(1)), int(n.group(1))
    if str(r.get("kbps", "")).isdigit():
        out["kbps"] = int(r["kbps"])
    return out


SWITCH = re.compile(r"alink: (\w+) \(snr (-?\d+) dB, lost (\d+), fec (\d+), score (\d+)\) "
                    r"-> (\d+)-(\d+): mcs (\d+)")


def air_switches(text):
    """The air unit's switch lines: [(why, snr, lost, fec, score, mcs)]."""
    out = []
    for line in text.splitlines():
        m = SWITCH.search(line)
        if m:
            g = m.groups()
            out.append((g[0], int(g[1]), int(g[2]), int(g[3]), int(g[4]), int(g[7])))
    return out


def new_lines(before, after):
    """Lines of `after` (a later tail of the same log) that are not in `before`."""
    b = before.splitlines()
    a = after.splitlines()
    for n in (3, 2, 1):                  # find where `before` ended in `after`
        if len(b) >= n:
            tail = b[-n:]
            for i in range(len(a) - n, -1, -1):
                if a[i:i + n] == tail:
                    return a[i + n:]
    return a


def summary(rows, every):
    """Per MCS: seconds, samples with lost packets, mean ground SNR."""
    per = {}
    for r in rows:
        if r["mcs"] is None:
            continue
        p = per.setdefault(r["mcs"], {"n": 0, "lost": 0, "snr": []})
        p["n"] += 1
        if r["lost"]:
            p["lost"] += 1
        if r["snr"]:
            p["snr"].append(r["snr"])
    lines = []
    for mcs in sorted(per):
        p = per[mcs]
        snr = "%.1f" % (sum(p["snr"]) / len(p["snr"])) if p["snr"] else "-"
        lines.append("  MCS %d: %4d s, mean SNR %5s dB, lost packets in %d of %d samples"
                     % (mcs, p["n"] * every, snr, p["lost"], p["n"]))
    return lines


# ---- the run ------------------------------------------------------------

def ground_now():
    try:
        if time.time() - os.stat(GS_LOG).st_mtime > STALE_S:
            return None
        with open(GS_LOG, errors="replace") as f:
            lines = f.read().splitlines()
    except OSError:
        return None
    return parse_ground(lines[-1]) if lines else None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--secs", type=int, default=300, help="how long to record (default 300)")
    ap.add_argument("--every", type=float, default=3.0, help="seconds between rows (default 3)")
    ap.add_argument("--enable", action="store_true",
                    help="set link_control = alink on the air unit (restarts its link) if it is not")
    ap.add_argument("--restore", action="store_true",
                    help="at the end, set link_control back to what it was")
    a = ap.parse_args()

    from rkfpvconf import FpvdWfb, TransportError
    air = FpvdWfb()

    def fpv(*args):
        try:
            return air.fpv(list(args))
        except TransportError as e:
            return {"ok": False, "error": str(e)}

    def wait_link(what):
        print(f"waiting for the air unit ({what}) ...", flush=True)
        for _ in range(10):
            r = fpv("status")
            if r.get("ok"):
                return r
        sys.exit("no answer from the air unit: check gs_start.sh / gs_remote.sh")

    r = fpv("get", "link_control", "alink_signal")
    if not r.get("ok"):
        sys.exit(f"air unit: {r.get('error')}")
    was = r["values"].get("link_control", "")
    print(f"air unit: link_control = {was or 'none'}, alink_signal = {r['values'].get('alink_signal') or 'snr'}")
    if was != "alink":
        if not a.enable:
            sys.exit("the adaptive link is off on the air unit; run with --enable")
        r = fpv("set", "link_control", "alink")
        if not r.get("ok"):
            sys.exit(f"set link_control: {r.get('error')}")
        fpv("restart", "link")           # the link drops: the reply may not come
        time.sleep(3)
        wait_link("link restarting")
    if ground_now() is None:
        print(f"warning: no recent reports in {GS_LOG}: start gs/alink_gs.sh "
              "(ALINK=1 gs/gs_start.sh or gs/gs_remote.sh)", file=sys.stderr)

    before = fpv("log", "rkfpv", "300").get("text", "")
    stamp = time.strftime("%Y%m%d-%H%M%S")
    path = os.path.join(HERE, "build", f"alink_run-{stamp}.csv")
    rows = []
    print("   t   snr  lost   fec | mcs  fec    kbps")
    t0 = time.monotonic()
    try:
        while time.monotonic() - t0 < a.secs:
            t = time.monotonic()
            g = ground_now()
            s = fpv("status")
            st = parse_status(s) if s.get("ok") else {"mcs": None, "fec_k": None, "fec_n": None, "kbps": None}
            row = {"t": round(t - t0, 1),
                   "snr": g["snr"] if g else None, "lost": g["lost"] if g else None,
                   "fec": g["fec_rec"] if g else None, **st}
            rows.append(row)

            def show(v, w):
                return ("%*s" % (w, v)) if v is not None else "%*s" % (w, "-")
            fec = f"{st['fec_k']}/{st['fec_n']}" if st["fec_k"] else "-"
            print(f"{row['t']:5.0f} {show(row['snr'], 4)} {show(row['lost'], 5)} {show(row['fec'], 5)} |"
                  f" {show(st['mcs'], 3)} {fec:>5} {show(st['kbps'], 6)}"
                  + ("" if s.get("ok") else "   (air unit did not answer)")
                  + ("" if g else "   (no ground reports)"), flush=True)
            time.sleep(max(0.0, a.every - (time.monotonic() - t)))
    except KeyboardInterrupt:
        print("stopped")

    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["t", "snr", "lost", "fec", "mcs", "fec_k", "fec_n", "kbps"])
        w.writeheader()
        w.writerows(rows)

    after = fpv("log", "rkfpv", "300").get("text", "")
    sw = air_switches("\n".join(new_lines(before, after)))
    print(f"\n{len(rows)} rows, {sum(1 for r in rows if r['mcs'] is None)} without an answer; {path}")
    print(f"air unit switched {len(sw)} times:")
    reasons = {}
    for why, snr, lost, fec, score, mcs in sw:
        reasons[why] = reasons.get(why, 0) + 1
        print(f"  {why:8s} snr {snr:3d} lost {lost:3d} fec {fec:3d} -> MCS {mcs}")
    if reasons:
        print("  by reason: " + ", ".join(f"{k} {v}" for k, v in sorted(reasons.items())))
    print("time per MCS (from the rows):")
    for line in summary(rows, a.every):
        print(line)

    if a.restore and was != "alink":
        fpv("set", "link_control", was or "none")
        fpv("restart", "link")
        time.sleep(3)
        wait_link("restoring link_control")
        print(f"link_control back to {was or 'none'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
