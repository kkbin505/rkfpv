---
title: "rkfpv Tutorial 3: Radio Settings and RTL8812 Best Practice"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 3
---

# rkfpv Tutorial 3: Radio Settings and RTL8812 Best Practice

Whether the picture survives a flight comes down to the radio settings. This part goes through the **Radio** tab, then gives the settings that worked best for me with 8812 cards, and the numbers behind them.

**You will need**

- the board connected to the configurator (part 2)
- a ground station that receives OpenIPC / wfb-ng: PixelPilot, an OpenIPC / Radxa ground station, or a Linux PC

**You will learn**

- channel, width, link ID and keys
- TX power for the 8812AU, 8812CU and 8812EU, and how to convert it to dBm
- MCS, FEC and the bitrate budget
- the settings I fly with, and why

> **RF safety and legality:** never power the WiFi card without antennas. Use a channel, width and TX power that are legal where you fly; that's on you. rkfpv's defaults (channel 161, TX power `auto`) aren't set for any country.

![Radio tab](/img/tutorial/03-radio-tab.png)
<!-- SHOT 03-radio-tab: desktop, Radio tab, whole form visible (channel … link_id), defaults loaded -->

## Channel, width and link ID: must match the ground

These three have the **link** tag. Change them on the air unit and you must change the ground station to match, or it receives nothing.

| Setting | Default | Notes |
|---|---|---|
| `channel` | 161 (5.805 GHz) | Must be legal where you fly. |
| `width` | 20 MHz | **Keep 20.** 40 MHz spreads the same power over twice the bandwidth (about 3 dB less range), and our bitrates don't need it. |
| `link_id` | 7669206 | Same as OpenIPC. |

The defaults are OpenIPC's. With channel 161 and the default key, PixelPilot, the OpenIPC / Radxa ground stations and `gs/gs_start.sh` on a Linux PC work out of the box.

### Keys

rkfpv ships **OpenIPC's default key pair, and it's public**: anyone on your channel can watch your video, and could spoof or jam the link. Fine on the bench. For anything more, make your own pair, see `docs/keys.md` in the repo ([wfb-ng](https://github.com/svpcom/wfb-ng) explains how the keys work). **Flashing a new image puts the default key back.**

## TX power: one setting per card, different units

rkfpv picks the driver from the card's USB ID, so each card type has its own TX power setting. Only the one for your card is used; the configurator marks it **in use**.

| Setting | Card | Unit | `auto` = |
|---|---|---|---|
| `txpower_8812au` | RTL8812AU | power index 1–63, about 0.5 dB per step (not exact dBm) | 55 (63 overheats without cooling) |
| `txpower_8812cu` | RTL8812CU / 8822CU | **level ÷ 2 = dBm** | 40 = 20 dBm, the chip's maximum |
| `txpower_8812eu` | RTL8812EU | **level ÷ 2 = dBm** | 40 = 20 dBm; high levels draw a lot of current |

CU / EU examples: 30 → 15 dBm, 36 → 18 dBm, 40 → 20 dBm.

- **Start low on the bench.** The **Bench** preset sets all three to 10. Full power at 1 m overloads the ground receiver, and a card with no airflow gets very hot.
- **Power isn't free in the air.** At high power the card pulls well over an amp. A weak 5 V supply sags on every transmit and the board can brown out. Give the card a proper 5 V BEC.

My first real flight was an 8812CU at 36 (18 dBm), 720p30: about 50–60 m in the woods without big problems. Now I fly the CU at 40.

TX power is **live**, so you can change it in flight.

![TX power rows with the in-use tag](/img/tutorial/03-txpower.png)
<!-- SHOT 03-txpower: Radio tab, the three txpower rows, highlight the "in use" tag on the row for the plugged-in card (FPV mode or after a flight) -->

## MCS, FEC and bitrate

These three go together; think of them as one choice.

**MCS (`mcs_index`)** is the modulation. Each step down needs roughly 3 dB less signal but carries less data:

| MCS | Raw rate (20 MHz, 1 stream) | Usable video bitrate |
|---|---|---|
| 0 | 6.5 Mbit/s | ~2000–2500 kbit/s |
| 1 | 13 Mbit/s | ~3800 kbit/s with FEC 8/16 |
| 2 | 19.5 Mbit/s | ~5500 kbit/s with FEC 8/16 |
| 3 | 26 Mbit/s | short range only |

**FEC (`fec_k` / `fec_n`)**: video goes out in blocks of `fec_n` packets, `fec_k` of them data, the rest recovery. Any `fec_k` of the `fec_n` are enough to rebuild the block.

- **8/12**: 1.5× airtime, can lose 4 of 12.
- **8/16**: 2× airtime, can lose **8 of 16**, so it rides out much longer bursts.

**Bitrate budget:** video bitrate × `fec_n` / `fec_k` has to fit in the raw rate with room to spare. I keep it under about 60%; that's where the table comes from. Going over doesn't make the picture sharper, packets just queue up and get dropped on the air unit.

The bitrate itself is on the **Video** tab (`bitrate`, kbit/s).

## What I fly with

| Setting | Value | Why |
|---|---|---|
| `width` | 20 | +3 dB over 40 MHz |
| `mcs_index` | **1** (2 at shorter range) | MCS 1 needs about 3 dB less signal than MCS 2 |
| `fec_k` / `fec_n` | **8 / 16** | rides out bursts of loss |
| `bitrate` (Video tab) | **3800** at MCS 1; up to about 5500 at MCS 2 | fits the budget at 8/16 |
| `stbc` / `ldpc` | 0 / 0 | both ends must support them; I tested with them off, so that's what I can vouch for |
| `slice_bytes` (Video tab) | **1300** | one slice per packet: a lost packet damages a strip, not the whole frame |
| `gop` (Video tab) | 30 | a keyframe every 1 s at 30 fps, every 0.5 s at 60 fps |
| TX power | low on the bench; CU/EU 36–40 in the air | see above |

```sh
fpv set mcs_index 1 fec_k 8 fec_n 16 bitrate 3800 stbc 0 ldpc 0 slice_bytes 1300 gop 30
```

`slice_bytes` applies at the next video restart; the rest are live.

> **PixelPilot and slices:** the current PixelPilot release (v0.25.0) can't show a multi-slice stream yet. It's fixed on PixelPilot's master branch but not released. If you use the release, set `slice_bytes 0` for now. The Radxa / Linux ground stations are fine.

![Radio tab with the recommended settings](/img/tutorial/03-recommended.png)
<!-- SHOT 03-recommended: Radio tab after entering MCS 1, FEC 8/16, STBC/LDPC 0, changed rows orange, before Save -->

![Video tab: bitrate and slice_bytes](/img/tutorial/03-video-slices.png)
<!-- SHOT 03-video-slices: Video tab, bitrate 3800 and slice_bytes 1300 entered, highlight the slice_bytes description -->

## The numbers behind it

I put the air unit behind a wall and let a script cycle through the combinations: 30 s each, every one twice, random order. The ground counted **seconds with lost packets after FEC**; each one is a glitch on screen. Air card RTL8812AU, `txpower_8812au` 40, 648p60.

**Medium signal** (RSSI about −77 dBm), seconds with loss out of 30:

| MCS | FEC | Bitrate | Loss-seconds | Lost packets |
|---|---|---|---|---|
| **1** | **8/16** | 3800 | **2.5** | 0.12% |
| 2 | 8/16 | 5500 | 6.5 | 0.23% |
| 1 | 4/8 | 3800 | 6.5 | 0.12% |
| 2 | 4/8 | 5500 | 12.5 | 0.29% |
| 1 | 8/12 | 5000 | 20.0 | 2.54% |
| 2 | 8/12 | 7500 | 23.5 | 1.13% |

**Weak signal** (about −83 dBm): everything lost packets, but MCS 1 with 8/16 still had the fewest bad seconds (17 of 30, the others 26–29.5).

**Strong signal** (about −66 dBm): all clean. So these settings only matter at the edge, which is exactly where you need them.

And in the air: with MCS 2, FEC 8/12, 3500 kbit/s and one slice per frame, the picture **froze** every time a packet was lost, already a few metres out. Next flight, 648p60 with MCS 2, FEC 8/16, 3800 kbit/s and `slice_bytes 1300`: **no whole-frame freezes at all**. A lost packet now shows as a short smeared strip that clears at the next keyframe.

**Caveat:** one spot, a few cards, a few flights. Your antennas, frame and field will be different. Take this as a starting point and keep the ground's `wfb_rx` stats from your own flights. Check the ground card too: I found one of my receiver cards had a dead RX chain.

## Checklist

- [ ] Channel legal where you fly, **same on the ground**; width 20
- [ ] TX power set for **your** card type (low on the bench)
- [ ] MCS 1, FEC 8/16, bitrate 3800 (or MCS 2 and up to 5500 at short range)
- [ ] `slice_bytes 1300` (0 with the PixelPilot release), then restart the video
- [ ] Own key pair if you fly at a busy field or turn on radio commands

**Next:** [Part 4: Camera settings](tutorial-04-camera-settings.md)
