#!/usr/bin/env python3
"""Add a centre-crop resolution to the LSC (lens shading) section of a rkaiq IQ json.

rkaiq needs an LSC entry for every sensor mode (see iq-add-binned-lsc.py).
A cropped mode sees only the middle of the lens, where there is less shading:
the full-resolution 17x17 gain grid is sampled again (bilinear) at the
positions of the cropped window's own 17x17 grid.

Only the first scene (normal/day, the one rkaiq starts with) is kept: the
stock GC2093 file has a complete second one (night). Parsing both took so much
RAM that the Mini, with the WiFi driver loaded, killed rkfpv at every start.

usage: iq-add-crop-lsc.py in.json out.json [SRC_WxH [DST_WxH]]
"""
import copy
import json
import sys

N = 17
CHANNELS = ("lsc_samples_red", "lsc_samples_greenR", "lsc_samples_greenB", "lsc_samples_blue")


def nodes(sizes):
    pos = [0]
    for s in sizes:
        pos.append(pos[-1] + s)
    return pos


def weights(src_nodes, points):
    """for each point: (cell index, fraction inside the cell)"""
    out = []
    for p in points:
        i = max(k for k in range(N - 1) if src_nodes[k] <= p)
        out.append((i, (p - src_nodes[i]) / (src_nodes[i + 1] - src_nodes[i])))
    return out


def resample(tbl, wx, wy):
    out = []
    for iy, fy in wy:
        for ix, fx in wx:
            a, b = tbl[iy * N + ix], tbl[iy * N + ix + 1]
            c, d = tbl[(iy + 1) * N + ix], tbl[(iy + 1) * N + ix + 1]
            out.append(round((a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy))
    return out


def sections(total):
    rem = total % 16
    return [total // 16 + (1 if (i * rem) // 16 != ((i + 1) * rem) // 16 else 0) for i in range(16)]


def main():
    src_json, dst_json = sys.argv[1], sys.argv[2]
    src = sys.argv[3] if len(sys.argv) > 3 else "1920x1080"
    dst = sys.argv[4] if len(sys.argv) > 4 else "1280x720"
    sw, sh = (int(v) for v in src.split("x"))
    w, h = (int(v) for v in dst.split("x"))
    assert w <= sw and h <= sh
    j = json.load(open(src_json))
    n = 0
    j["main_scene"] = j["main_scene"][:1]
    j["main_scene_len"] = 1
    for main_scene in j["main_scene"]:
        dropped = [s["name"] for s in main_scene["sub_scene"][1:]]
        main_scene["sub_scene"] = main_scene["sub_scene"][:1]
        main_scene["sub_scene_len"] = 1
        if dropped:
            print(f"scenes dropped: {', '.join(dropped)}")
        for sub in main_scene["sub_scene"]:
            for isp in sub.values():
                if not isinstance(isp, dict) or "lsc_v2" not in isp:
                    continue
                lsc = isp["lsc_v2"]
                res = lsc["common"]["resolutionAll"]
                if any(r["name"] == dst for r in res):
                    continue
                base = next(r for r in res if r["name"] == src)
                r = copy.deepcopy(base)
                r["name"] = dst
                r["lsc_sect_size_x"], r["lsc_sect_size_y"] = sections(w), sections(h)
                assert sum(r["lsc_sect_size_x"]) == w and sum(r["lsc_sect_size_y"]) == h
                bx, by = nodes(base["lsc_sect_size_x"]), nodes(base["lsc_sect_size_y"])
                assert bx[-1] == sw and by[-1] == sh, (bx[-1], by[-1])
                wx = weights(bx, [(sw - w) // 2 + p for p in nodes(r["lsc_sect_size_x"])])
                wy = weights(by, [(sh - h) // 2 + p for p in nodes(r["lsc_sect_size_y"])])
                res.append(r)
                lsc["common"]["resolutionAll_len"] = len(res)
                tables = lsc["tbl"]["tableAll"]
                for t in [t for t in tables if t["resolution"] == src]:
                    t2 = copy.deepcopy(t)
                    t2["name"] = t["name"].replace(src, dst)
                    t2["resolution"] = dst
                    for c in CHANNELS:
                        assert len(t[c]["uCoeff"]) == N * N
                        t2[c]["uCoeff"] = resample(t[c]["uCoeff"], wx, wy)
                    tables.append(t2)
                lsc["tbl"]["tableAll_len"] = len(tables)
                n += 1
    assert n, f"no LSC section with {src} found"
    json.dump(j, open(dst_json, "w"), separators=(",", ":"))
    print(f"{dst}: added to {n} LSC section(s)")


if __name__ == "__main__":
    main()
