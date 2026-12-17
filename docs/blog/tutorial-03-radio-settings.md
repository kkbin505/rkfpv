---
title: "rkfpv Tutorial 3: Radio Settings and RTL8812 Best Practice"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 3
---

# rkfpv Tutorial 3: Radio Settings and RTL8812 Best Practice

The radio settings decide whether the picture survives the flight. In this part we go through the **Radio** tab one setting at a time, then I give you the settings that worked best in my tests with RTL8812 cards, together with the numbers behind them.

**You will need**

- the board connected to the configurator (part 2)
- a ground station that receives OpenIPC / wfb-ng: PixelPilot, an OpenIPC / Radxa ground station, or a Linux PC

**You will learn**

- channel, width, link ID and keys
- TX power for the 8812AU, 8812CU and 8812EU, and how to convert it to dBm
- MCS, FEC and the bitrate budget
- the settings I recommend, and why

> **RF safety and legality:** never power the WiFi card without antennas. You are responsible for a channel, width and TX power that are legal where you fly. rkfpv's defaults (channel 161, TX power `auto`) are not set for any country.

![Radio tab](/img/tutorial/03-radio-tab.png)
<!-- SHOT 03-radio-tab: desktop, Radio tab, whole form visible (channel … link_id), defaults loaded -->

## Channel, width and link ID: must match the ground

These three carry the **link** tag. If you change them on the air unit, change the ground station to the same values, or the ground receives nothing.

| Setting | Default | Notes |
|---|---|---|
| `channel` | 161 (5.805 GHz) | Must be legal where you fly. |
| `width` | 20 MHz | **Keep 20.** 40 MHz spreads the same power over twice the bandwidth, which costs about 3 dB of range, and our bitrates don't need it. |
| `link_id` | 7669206 | Same as OpenIPC. Change it only if you also change it on the ground. |

The defaults match OpenIPC. With channel 161 and the default key, **PixelPilot**, the OpenIPC / Radxa ground stations and `gs/gs_start.sh` on a Linux PC work out of the box.

### Keys

wfb-ng encrypts every packet with a key pair: `drone.key` on the air unit, `gs.key` on the ground. rkfpv ships **OpenIPC's default pair, which is public**. Anyone on your channel can watch your video, and could spoof or jam the link. That's fine for bench tests. For anything more, make your own pair with `wfb_keygen` (see `docs/keys.md` in the repo). Remember that **flashing a new image puts the default key back**.

## TX power: per card, in different units

rkfpv picks the driver from the card's USB ID, so there's one TX power setting per card type. Only the one for your card is used; the configurator marks it **in use**.

| Setting | Card | Unit | `auto` = |
|---|---|---|---|
| `txpower_8812au` | RTL8812AU | power index 1–63, about 0.5 dB per step (not exact dBm) | 55 (63 overheats without cooling) |
| `txpower_8812cu` | RTL8812CU / 8822CU | **level ÷ 2 = dBm** | 40 = 20 dBm, the chip's maximum |
| `txpower_8812eu` | RTL8812EU | **level ÷ 2 = dBm** | 40 = 20 dBm; high levels draw a lot of current |

Examples for the CU and EU: 30 → 15 dBm, 36 → 18 dBm, 40 → 20 dBm.

- **On the bench, start low.** The **Bench** preset sets all three to 10. Full power at 1 m overloads the ground receiver, and a card with no airflow gets very hot.
- **In the air, more power isn't free.** At high power the card draws well over an amp. A weak 5 V supply then sags every time the card transmits, and the board can brown out. Power the card from a proper 5 V BEC (part 1's wiring; more on power in later parts).

TX power is **live**: it changes immediately, even in flight.

![TX power rows with the in-use tag](/img/tutorial/03-txpower.png)
<!-- SHOT 03-txpower: Radio tab, the three txpower rows, highlight the "in use" tag on the row for the plugged-in card (FPV mode or after a flight) -->

## MCS, FEC and bitrate

These three work together, so it helps to think of them as one decision.

**MCS (`mcs_index`)** is the modulation. Each step down needs roughly 3 dB less signal but carries less data:

| MCS | Raw rate (20 MHz, 1 stream) | Usable video bitrate |
|---|---|---|
| 0 | 6.5 Mbit/s | ~2000–2500 kbit/s |
| 1 | 13 Mbit/s | ~3800 kbit/s with FEC 8/16 |
| 2 | 19.5 Mbit/s | ~5500 kbit/s with FEC 8/16 |
| 3 | 26 Mbit/s | short range only |

**FEC (`fec_k` / `fec_n`)**: the video is sent in blocks of `fec_n` packets, of which `fec_k` carry data and the rest are recovery packets. Any `fec_k` of the `fec_n` packets are enough to rebuild the block.

- **8/12**: 4 recovery packets per 8 data packets, 1.5× airtime. Can lose up to 4 of 12.
- **8/16**: 8 recovery packets, 2× airtime. Can lose up to **8 of 16**, so it survives much longer bursts of loss.

**The bitrate budget:** video bitrate × `fec_n` / `fec_k` must fit comfortably in the raw rate. I keep it under about 60%. That's where the table's numbers come from. Going over doesn't make the picture sharper; packets just queue up and get dropped on the air unit.

The bitrate itself is on the **Video** tab (`bitrate`, kbit/s).

## My recommended settings

| Setting | Value | Why |
|---|---|---|
| `width` | 20 | +3 dB compared with 40 MHz |
| `mcs_index` | **1** (2 at shorter range) | MCS 1 needs about 3 dB less signal than MCS 2 |
| `fec_k` / `fec_n` | **8 / 16** | survives bursts of loss |
| `bitrate` (Video tab) | **3800** at MCS 1; up to about 5500 at MCS 2 | fits the budget at 8/16 |
| `stbc` / `ldpc` | 0 / 0 | both ends must support them; my tests ran with them off, so that's what I can vouch for |
| `slice_bytes` (Video tab) | **1300** | one slice per packet: a lost packet damages a strip, not the whole frame |
| `gop` (Video tab) | 30 | a keyframe every 1 s at 30 fps, every 0.5 s at 60 fps |
| TX power | low on the bench; CU/EU 36–40 in the air | see above |

In commands:

```sh
fpv set mcs_index 1 fec_k 8 fec_n 16 bitrate 3800 stbc 0 ldpc 0 slice_bytes 1300 gop 30
```

`slice_bytes` applies at the next video restart; the others are live.

![Radio tab with the recommended settings](/img/tutorial/03-recommended.png)
<!-- SHOT 03-recommended: Radio tab after entering MCS 1, FEC 8/16, STBC/LDPC 0, changed rows orange, before Save -->

![Video tab: bitrate and slice_bytes](/img/tutorial/03-video-slices.png)
<!-- SHOT 03-video-slices: Video tab, bitrate 3800 and slice_bytes 1300 entered, highlight the slice_bytes description -->

## The numbers behind it

I put the air unit behind a wall and let a script switch between the combinations: 30 seconds each, every combination twice, in random order. The ground counted the **seconds with lost packets after FEC**. Each of those seconds is a glitch in the picture. Air card RTL8812AU at `txpower_8812au` 40, 648p60.

**Medium signal** (RSSI about −77 dBm), seconds with loss out of 30:

| MCS | FEC | Bitrate | Loss-seconds | Lost packets |
|---|---|---|---|---|
| **1** | **8/16** | 3800 | **2.5** | 0.12% |
| 2 | 8/16 | 5500 | 6.5 | 0.23% |
| 1 | 4/8 | 3800 | 6.5 | 0.12% |
| 2 | 4/8 | 5500 | 12.5 | 0.29% |
| 1 | 8/12 | 5000 | 20.0 | 2.54% |
| 2 | 8/12 | 7500 | 23.5 | 1.13% |

**Weak signal** (RSSI about −83 dBm): every setting lost packets, but MCS 1 with 8/16 still had the fewest seconds with loss (17 of 30, against 26–29.5 for the others).

**Strong signal** (RSSI about −66 dBm): every combination was essentially clean. So these settings only matter at the edge, but that's exactly where you need them.

Then in the air: with the old 8/12 settings and one slice per frame, the picture **froze for a moment** every few metres whenever a packet was lost. With MCS 2, FEC 8/16, 3800 kbit/s and `slice_bytes 1300`, my next flight had **no whole-frame freezes at all**. A lost packet now shows up as a short smeared strip that clears at the next keyframe.

**Caveat:** this is one location, a handful of cards and a few flights. Your antennas, frame and environment will differ. Use these as a starting point, and keep the ground station's log (`wfb_rx` statistics) from your own flights.

## Checklist

- [ ] Channel legal where you fly, **same on the ground**; width 20
- [ ] TX power set for **your** card type (low on the bench)
- [ ] MCS 1, FEC 8/16, bitrate 3800 (or MCS 2 and up to 5500 at short range)
- [ ] `slice_bytes 1300`, then restart the video
- [ ] Own key pair if you fly at a busy field or turn on radio commands

**Next:** [Part 4: Camera settings](tutorial-04-camera-settings.md)
