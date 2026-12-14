---
title: "Why replace majestic: rkfpv's technical approach"
summary: The picture tore on every sideways pan, the same on three ground stations, so the problem was in the air. So rkfpv calls the Rockchip SDK directly with its own streamer.
tags: Architecture, Encoding
---

rkfpv started from a very specific problem: **the picture tore and shifted on sideways pans**. PixelPilot, Linux and CoreELEC ground stations all showed the same thing, so the problem was on the air side.

## What majestic is

majestic is OpenIPC's streamer. It's **closed source**, shipped only as binaries for each chip. It wraps each vendor's SDK and configures capture, ISP, encoding and output through one `majestic.yaml`. In FPV mode it hands the stream to `wfb_tx`.

The catch: encoder internals (wrap, slices, peak bitrate and so on) can only be changed where it exposes them, and when something goes wrong there's no source to read.

With only one chip vendor (Rockchip), the vendor SDK can be called directly and the majestic layer dropped. The cost is a program tied to the chip, and losing features FPV doesn't need, like RTSP and a web preview.

## The architecture now

```
SC3336 ─► rkaiq(ISP) ─► RKMPI VI ─► VENC H.265 ─► rkfpv(RTP packing) ─► UDP 127.0.0.1:5600
                                                                          │
FC ◄─UART3─► mavbridge ◄─UDP 14550/14551─►                               ▼
                                              wfb_tx / wfb_rx ─► RTL8812AU (monitor-mode injection)
```

| Layer | Before (OpenIPC) | Now |
|---|---|---|
| Capture + ISP + encode | majestic (closed) | **rkfpv** (own code, RKMPI) |
| Encoder settings | `majestic.yaml` + `cli` | `/etc/rkfpv.conf` |
| Radio link | wfb-ng | wfb-ng (unchanged) |

The ground side needs no changes: it still receives H.265 RTP on UDP 5600.

## Defaults

- 1280×720 @ 30 fps, H.265 CBR 3500 kbps, GOP 30
- Plenty of headroom at MCS 2 (about 6 Mbps)
- wrap off by default, to rule out the camera-side encoder as the cause of tearing; slices and intra refresh are optional

As an aside: OpenIPC's stock config writes 8000 kbps at 60 fps on first boot, while MCS 2, 20 MHz and FEC 8/12 in `wfb.yaml` give only about 6 Mbps usable. **The bitrate was more than the link could carry.**

The full roadmap is in the repo at [docs/技术路线.md](https://github.com/kkbin505/rkfpv/blob/main/docs/技术路线.md) (Chinese).
