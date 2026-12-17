---
title: "rkfpv Tutorial 4: Camera Settings"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 4
---

# rkfpv Tutorial 4: Camera Settings

Now that the link is set up, let's make the picture good. This part covers resolution and frame rate, orientation, the video encoder, and the image settings: exposure, colour and noise reduction. They're spread over the **Camera**, **Video**, **Image** and **Live** tabs.

**You will need**

- the board on USB with the configurator open (part 2)
- the camera connected (SC3336)
- ideally **▶ Preview** running, so you see each change straight away

**You will learn**

- choosing `video_mode`: 720p30, 1080p30, 1296p30 or 648p60
- mirror and flip for a camera mounted upside down
- encoder settings: bitrate, keyframe interval, slices
- exposure for FPV: short exposure and ground-first metering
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

648p60 is marked **experimental** in the docs, but it's what I fly on the Mini now. The picture is a little softer than 720p, and motion is much smoother. Changing `video_mode` is a **restart** setting: click **Restart** after Save.

```sh
fpv set video_mode 648p60 && fpv restart video
```

If a combination doesn't fit, rkfpv falls back to 1280x720 at 30 fps and logs why (`fpv log rkfpv`), so you always get a picture.

![Camera tab with video_mode](/img/tutorial/04-camera-tab.png)
<!-- SHOT 04-camera-tab: Camera tab, video_mode dropdown open showing 720p30 / 1080p30 / 1296p30 / 648p60 / custom; mirror and flip below -->

### Mirror and flip

The defaults assume the camera is upright. If the picture is upside down, set **both** `mirror` and `flip` to 1. Together they rotate the picture by 180°.

## Encoder (Video tab)

| Setting | Default | What it does |
|---|---|---|
| `bitrate` | 3500 kbit/s | Video bitrate. Must fit the radio budget from part 3 (3800 at MCS 1, FEC 8/16). |
| `rc` | cbr | Constant bitrate is predictable for the radio; keep it. |
| `gop` | 30 | Frames between keyframes. 30 = 1 s at 30 fps, 0.5 s at 60 fps. After lost packets the picture is fully repaired at the next keyframe, so a shorter GOP recovers faster but costs some quality. |
| `slice_bytes` | 0 | **Set 1300** (part 3): a lost packet then damages a strip instead of the whole frame. |
| `stat_time` | 1 s | Rate-control window. Short = smaller bitrate peaks. |

## Exposure: the most important setting for FPV (Image tab)

The SC3336's IQ file (the sensor's tuning file) was made for a security camera. It allows up to 30 ms exposure, which gives heavy **motion blur** in a fast turn. For FPV, shorter is better:

| Setting | Recommended | Why |
|---|---|---|
| `isp_exp_max` | **2–8 ms** (IQ: 30) | less motion blur. Darker and noisier in low light, so in the evening go towards 8 |
| `isp_metering` | `bottom_strong` (default) | exposes for the ground, so a bright sky doesn't turn the ground black |
| `isp_hlc` | 50 (default) | highlight compensation: holds back the sky together with bottom metering |
| `isp_ev` | iq; try −30 outdoors | exposure compensation, negative = darker |
| `isp_ae_strategy` | iq; try `highlight` outdoors | `highlight` keeps the sky and sunlit areas from clipping |
| `isp_drc` | iq; try 30–50 | local tone mapping: lifts shadows and holds back highlights in the same frame |

Every Image-tab setting is **live**: move a slider and the preview changes within a frame or two. Start with `isp_exp_max`, then work through the outdoor settings if the sky clips.

![Image tab, Exposure section](/img/tutorial/04-image-exposure.png)
<!-- SHOT 04-image-exposure: Image tab, Exposure section with isp_exp_max set to 6, isp_metering bottom_strong, preview visible on the right -->

**Don't combine** `isp_blc` (backlight compensation) with highlight compensation. It replaces the metering setting and clips a quarter of the picture.

## Colour and noise

- **Picture**: `isp_brightness`, `isp_contrast`, `isp_saturation`, `isp_hue` (128 = neutral), `isp_sharpness`, and white balance `isp_wb` (auto, daylight, cloudy…).
- **Noise & detail**: spatial and temporal noise reduction are **off by default**. Temporal NR (3DNR) smears and ghosts on fast motion, which is the last thing you want in FPV. Turn spatial NR on lightly if night flights get too noisy.
- **Dehaze** `isp_dehaze`: leave it at iq unless you fly in haze.

Every setting has an **iq** value, which means "use the IQ file's own value". Setting a value back to `iq` undoes your change.

## The Live tab

The **Live** tab is a big preview with the most-used sliders underneath. It's the quickest way to tune by eye: point the camera out of the window and adjust exposure and colour until it looks right.

![Live tab with sliders](/img/tutorial/04-live-tab.png)
<!-- SHOT 04-live-tab: Live tab, big preview of an outdoor scene through a window, sliders below -->

## IQ files

At the bottom of the Image tab you can download the IQ file, upload an edited one, switch between **stock** and your copy (`iq_dir`), and roll back to an earlier version. If a custom IQ file fails to load, rkfpv **falls back to the stock file**, so a bad edit can't leave you without a picture. Most people never need to touch it: the settings above cover normal tuning.

![IQ file section](/img/tutorial/04-iq.png)
<!-- SHOT 04-iq: Image tab, IQ file section with stock / custom switch, upload, history -->

## A good starting point

```sh
fpv set video_mode 648p60 isp_exp_max 6 isp_metering bottom_strong
fpv set bitrate 3800 gop 30 slice_bytes 1300
fpv restart video
```

Then go outside, record a short clip (part 5), and adjust `isp_ev` / `isp_ae_strategy` if the sky clips.

## Checklist

- [ ] `video_mode` chosen (720p30 safe, 648p60 for low latency)
- [ ] Picture the right way up (`mirror` + `flip`)
- [ ] `isp_exp_max` 2–8 ms
- [ ] Noise reduction off, or very light
- [ ] Bitrate within the radio budget from part 3

**Next:** [Part 5: DVR settings](tutorial-05-dvr-settings.md)
