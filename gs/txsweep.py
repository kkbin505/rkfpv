#!/usr/bin/env python3
"""TX power sweep over the wfb-ng link: step the air unit's txpower level,
measure RSSI on this ground station, show where output stops rising.

    gs/txsweep.py                      default levels for the card in use
    gs/txsweep.py --levels 20,30,40    own list
    gs/txsweep.py --hold 20 --fade 120

Needs gs/gs_start.sh + gs/gs_remote.sh (sudo) and a steady video stream.
Keep both ends still for the whole run. Every level is 0.5 dB on all three
cards (8812AU index, 8812CU/EU level / 2 = dBm), so a step of N levels
should raise RSSI by N/2 dB. The original level is always restored, also
on Ctrl-C or when the link drops (a brown-out at high power looks like
that: give the card its own 5 V supply).
"""
import argparse
import csv
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "configurator"))
from rkfpvconf import FpvdWfb, TransportError  # noqa: E402

DEFAULT_LEVELS = {
    "txpower_8812cu": [20, 30, 40, 45],          # chip maximum is about 40 (20 dBm)
    "txpower_8812eu": [20, 30, 40, 48],          # 54 (27 dBm) only with cooling + BEC
    "txpower_8812au": [20, 30, 40, 50, 55, 63],
}
DB_PER_LEVEL = 0.5


class Log:
    """follows wfb_rx's per-second log (gs_start.sh writes it)"""

    def __init__(self, path):
        self.f = open(path, "r", errors="replace")
        self.f.seek(0, os.SEEK_END)

    def skip(self):
        self.f.seek(0, os.SEEK_END)

    def measure(self, seconds):
        """average of `seconds` PKT lines: per-antenna RSSI (packet-weighted),
        packets/s, lost %, FEC-recovered %"""
        cnt, acc = {}, {}
        t = uniq = lost = fec = 0
        deadline = time.time() + seconds + 5
        buf = ""
        while t < seconds and time.time() < deadline:
            chunk = self.f.read()
            if not chunk:
                time.sleep(0.2)
                continue
            buf += chunk
            *lines, buf = buf.split("\n")
            for line in lines:
                f = line.split("\t")
                if len(f) >= 5 and f[1] == "RX_ANT":
                    a = f[4].split(":")
                    n, avg = int(a[0]), int(a[2])
                    cnt[f[3]] = cnt.get(f[3], 0) + n
                    acc[f[3]] = acc.get(f[3], 0) + n * avg
                elif len(f) >= 3 and f[1] == "PKT":
                    p = [int(x) for x in f[2].split(":")]
                    uniq += p[5]; fec += p[6]; lost += p[7]; t += 1
                    if t >= seconds:
                        break
        ants = {k: acc[k] / cnt[k] for k in sorted(cnt) if cnt[k]}
        tot = uniq + lost
        return {
            "seconds": t,
            "pkt_s": uniq / t if t else 0,
            "lost_pct": 100 * lost / tot if tot else 100.0,
            "fec_pct": 100 * fec / uniq if uniq else 0.0,
            "ants": ants,
            "rssi": sum(ants.values()) / len(ants) if ants else None,
        }


def fpv(link, *args, quiet=False):
    try:
        r = link.fpv([str(a) for a in args])
    except TransportError as e:
        if not quiet:
            print(f"  no reply to `fpv {' '.join(map(str, args))}`: {e}")
        return None
    if not r.get("ok") and not quiet:
        print(f"  fpv {' '.join(map(str, args))}: {r.get('error')}")
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--levels", help="comma separated txpower levels (default per card)")
    ap.add_argument("--hold", type=int, default=10, help="seconds measured per level (10)")
    ap.add_argument("--settle", type=float, default=3, help="seconds after a change before measuring (3)")
    ap.add_argument("--fade", type=int, default=60,
                    help="stay at the top level this long, then measure again for heat fade (60, 0 = off)")
    ap.add_argument("--log", default=os.path.join(HERE, "build", "wfb_rx.log"))
    ap.add_argument("--csv", default=os.path.join(HERE, "build", time.strftime("txsweep-%Y%m%d-%H%M%S.csv")))
    o = ap.parse_args()

    link = FpvdWfb()
    st = fpv(link, "status")
    if not st or not st.get("ok"):
        print("air unit does not answer over the link: gs_start.sh + gs_remote.sh running? remote_enabled on?")
        return 2
    key, orig = st.get("txpower_key"), st.get("txpower") or "auto"
    if not key:
        print("air unit reports no WiFi adapter")
        return 2
    levels = [int(x) for x in o.levels.split(",")] if o.levels else DEFAULT_LEVELS.get(key)
    if not levels or any(not 1 <= x <= 63 for x in levels):
        print("levels must be 1..63")
        return 2
    print(f"{key}: now {orig} ({st.get('txpower_iw_dbm') or '?'} dBm reported), "
          f"board {st.get('temp_c') or '?'} C; levels {levels}, {o.hold} s each")

    log = Log(o.log)
    rows = []
    try:
        for i, lv in enumerate(levels + ([levels[-1]] if o.fade else [])):
            fade = o.fade and i == len(levels)
            if fade:
                print(f"holding level {lv} for {o.fade} s (heat check) ...")
                time.sleep(o.fade)
            else:
                r = fpv(link, "set", key, lv)
                if r is not None and not r.get("ok"):
                    break
                time.sleep(o.settle)
            log.skip()
            m = log.measure(o.hold)
            s2 = fpv(link, "status", quiet=True) or {}
            row = {"level": lv, "fade": int(bool(fade)), "iw_dbm": s2.get("txpower_iw_dbm", ""),
                   "temp_c": s2.get("temp_c", ""), **{k: m[k] for k in ("pkt_s", "lost_pct", "fec_pct", "rssi")},
                   "ants": m["ants"]}
            rows.append(row)
            ants = " ".join(f"ant{k} {v:.0f}" for k, v in m["ants"].items()) or "no packets"
            print(f"  level {lv:2d}{' (after hold)' if fade else ''}: {ants}, "
                  f"{m['pkt_s']:.0f} pkt/s, lost {m['lost_pct']:.1f}%, board {row['temp_c'] or '?'} C")
            base = rows[0]["pkt_s"]
            if base and m["pkt_s"] < 0.2 * base:
                print("  link collapsed (packets < 20% of the first level): stopping. "
                      "Brown-out or overheating? Check dmesg for 'voltage jitter'.")
                break
    except KeyboardInterrupt:
        print("\ninterrupted")
    finally:
        r = fpv(link, "set", key, orig, quiet=True)
        print(f"restored {key} = {orig}" + ("" if r and r.get("ok") else "  (NOT confirmed: check by hand)"))

    if not rows:
        return 1
    with open(o.csv, "w", newline="") as f:
        names = sorted({k for r in rows for k in r["ants"]})
        w = csv.writer(f)
        w.writerow(["level", "fade", "iw_dbm", "temp_c", "pkt_s", "lost_pct", "fec_pct", "rssi_avg"] +
                   [f"rssi_ant{k}" for k in names])
        for r in rows:
            w.writerow([r["level"], r["fade"], r["iw_dbm"], r["temp_c"], f"{r['pkt_s']:.0f}",
                        f"{r['lost_pct']:.1f}", f"{r['fec_pct']:.1f}",
                        "" if r["rssi"] is None else f"{r['rssi']:.1f}"] +
                       [f"{r['ants'][k]:.1f}" if k in r["ants"] else "" for k in names])

    print(f"\n{'level':>5} {'rssi':>6} {'step':>6} {'expect':>6}  verdict")
    prev = None
    for r in rows:
        x = r["rssi"]
        if x is None:
            print(f"{r['level']:>5} {'-':>6}")
            continue
        if r["fade"]:
            d = x - prev[1]
            print(f"{r['level']:>5} {x:6.1f} {d:+6.1f} {0:+6.1f}  "
                  + ("FADES with heat: use a lower level or cool the card" if d < -3 else "holds"))
            continue
        if prev is None:
            print(f"{r['level']:>5} {x:6.1f}")
        else:
            d, e = x - prev[1], (r["level"] - prev[0]) * DB_PER_LEVEL
            v = "ok" if d >= 0.5 * e else ("FLAT: no more output here" if d < 0.25 * e else "weak gain")
            print(f"{r['level']:>5} {x:6.1f} {d:+6.1f} {e:+6.1f}  {v}")
        prev = (r["level"], x)
    print(f"\nsaved {o.csv}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
