---
title: "rkfpv Tutorial 4: Camera Settings"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 4
---

# rkfpv Tutorial 4: Camera Settings

The link works, now let's make the picture look good. This part covers resolution and frame rate, orientation, the encoder, and the image settings (exposure, colour, noise reduction). They live on the **Camera**, **Video**, **Image** and **Live** tabs.

**You will need**

- the board on USB with the configurator open (part 2)
- the SC3336 camera connected
- **▶ Preview** running, so you see every change right away

**You will learn**

- which `video_mode` to pick: 720p30, 1080p30, 1296p30 or 648p60
- mirror and flip for an upside-down camera
- encoder settings: bitrate, keyframe interval, slices
- exposure for FPV: short exposure, meter for the ground
- IQ files, and how to get back to stock

## Resolution and frame rate (Camera tab)

One setting, `video_mode`, picks both:

| `video_mode` | Picture | Notes |
|---|---|---|
| **720p30** (default) | 1280x720, 30 fps | full sensor, safe choice |
| 1080p30 | 1920x1080, 30 fps | needs more bitrate for the same quality |
| 1296p30 | 2304x1296, 30 fps | full sensor resolution |
| **648p60** | 1152x648, 60 fps | 2x2-binned sensor mode, **lower latency** (about 50–60 ms vs about 70 ms at 30 fps on the bench) |
| custom | your own `size` / `fps` / `sensor` | for experiments |

648p60 is still marked experimental, but I've flown it on the Mini. The picture is a bit softer than 720p and motion is much smoother. When I went back to 720p30 it felt noticeably less smooth. The catch: the sensor can't do 60 fps and a 1080p DVR recording at the same time (part 5), so it's either smooth goggles or a sharp recording.

`video_mode` is a **restart** setting: click **Restart** after Save.

```sh
fpv set video_mode 648p60 && fpv restart video
```

If a combination doesn't fit, rkfpv falls back to 1280x720 at 30 fps and logs why (`fpv log rkfpv`), so you always get a picture.

![Camera tab with video_mode](/img/tutorial/04-camera-tab.png)
<!-- SHOT 04-camera-tab: Camera tab, video_mode dropdown open showing 720p30 / 1080p30 / 1296p30 / 648p60 / custom; mirror and flip below -->

### Mirror and flip

The default is an upright camera. If your picture is upside down, set **both** `mirror` and `flip` to 1. Together that's a 180° turn.

## Encoder (Video tab)

| Setting | Default | What it does |
|---|---|---|
| `bitrate` | 3500 kbit/s | Video bitrate. Has to fit the radio budget from part 3 (3800 at MCS 1, FEC 8/16). |
| `rc` | cbr | Constant bitrate is predictable for the radio. Keep it. |
| `gop` | 30 | Frames between keyframes. 30 = 1 s at 30 fps, 0.5 s at 60 fps. After packet loss the picture is fully repaired at the next keyframe, so a shorter GOP recovers faster but costs a bit of quality. |
| `slice_bytes` | 0 | **Set 1300** (part 3): a lost packet then breaks a strip, not the whole frame. |
| `stat_time` | 1 s | Rate-control window. Shorter = smaller bitrate peaks. |

## Exposure: the setting that matters most (Image tab)

The SC3336 IQ file (the sensor's tuning file) was made for a security camera. It allows up to 30 ms of exposure, which means heavy **motion blur** in a fast turn. For FPV you want it short:

| Setting | Recommended | Why |
|---|---|---|
| `isp_exp_max` | **2–8 ms** (IQ: 30) | less motion blur. Darker and noisier in low light, so go towards 8 in the evening |
| `isp_metering` | `bottom_strong` (default), or `bottom` | exposes for the ground, so a bright sky doesn't turn the ground black |
| `isp_hlc` | 50 (default) | highlight compensation: holds back the sky together with bottom metering |
| `isp_ev` | iq; try −30 outdoors | exposure compensation, negative = darker |
| `isp_ae_strategy` | iq; try `highlight` outdoors | `highlight` keeps the sky and sunlit areas from clipping |
| `isp_drc` | iq; try 30–60 | local tone mapping: lifts shadows and holds back highlights in the same frame |

With the defaults, my first outdoor flights came out **overexposed**: the backlit sky and sun clipped, while the ground looked fine. What helped, from my own tests:

- On a cloudy day I compared settings in pairs against the defaults. `isp_ae_strategy highlight` + `isp_drc 60` (with `isp_hlc` at 50) cut the clipped area from about 12 % to 7 %, and the ground stayed about as bright.
- On another overcast day I only changed `isp_metering` from `bottom_strong` to `bottom`, and by eye it looked better.

Neither is the default yet: I want more flights first. Try them and see what you like.

Every Image-tab setting is **live**: move a slider and the preview changes within a frame or two. Start with `isp_exp_max`, then go through the outdoor settings if the sky clips.

![Image tab, Exposure section](/img/tutorial/04-image-exposure.png)
<!-- SHOT 04-image-exposure: Image tab, Exposure section with isp_exp_max set to 6, isp_metering bottom_strong, preview visible on the right -->

**Don't combine** `isp_blc` (backlight compensation) with highlight compensation. It replaces the metering setting and clips a quarter of the picture.

One more thing: my camera shows a purple blob in the bottom-left corner of every frame, probably light leaking in around the lens. No setting fixes that, so check your camera before you blame the settings.

## Colour and noise

- **Picture**: `isp_brightness`, `isp_contrast`, `isp_saturation`, `isp_hue` (128 = neutral), `isp_sharpness`, and white balance `isp_wb` (auto, daylight, cloudy…).
- **Noise & detail**: spatial and temporal noise reduction are **off by default**. Temporal NR (3DNR) smears and ghosts on fast motion, the last thing you want in FPV. If night flights get too noisy, turn spatial NR on lightly.
- **Dehaze** `isp_dehaze`: leave it at iq unless you fly in haze.

Every setting has an **iq** value, meaning "use the IQ file's own value". Setting it back to `iq` undoes your change.

## The Live tab

The **Live** tab is a big preview with the most-used sliders underneath. It's the quickest way to tune by eye: point the camera out of the window and play with exposure and colour until it looks right.

![Live tab with sliders](/img/tutorial/04-live-tab.png)
<!-- SHOT 04-live-tab: Live tab, big preview of an outdoor scene through a window, sliders below -->

## IQ files

At the bottom of the Image tab you can download the IQ file, upload an edited one, switch between **stock** and your copy (`iq_dir`), and roll back to an earlier version. If your IQ file fails to load, rkfpv **falls back to stock**, so a bad edit can't leave you without a picture. You probably won't need this: the settings above cover normal tuning.

![IQ file section](/img/tutorial/04-iq.png)
<!-- SHOT 04-iq: Image tab, IQ file section with stock / custom switch, upload, history -->

## A good starting point

```sh
fpv set video_mode 648p60 isp_exp_max 6 isp_metering bottom_strong
fpv set bitrate 3800 gop 30 slice_bytes 1300
fpv restart video
```

Then go outside, record a short clip (part 5), and adjust `isp_ev` / `isp_ae_strategy` / `isp_drc` if the sky clips.

## Checklist

- [ ] `video_mode` chosen (720p30 safe, 648p60 for low latency)
- [ ] Picture the right way up (`mirror` + `flip`)
- [ ] `isp_exp_max` 2–8 ms
- [ ] Noise reduction off, or very light
- [ ] Bitrate within the radio budget from part 3

**Next:** [Part 5: DVR settings](tutorial-05-dvr-settings.md)
