# rkfpv tutorial series: plan

Blog first, then a video per post. Every post exists in English (`.md`) and
Chinese (`.zh.md`). Written against **alpha-rc2** (d0049ae): Mini A/B images,
OSD tab, `video_mode`, hotspot. `main` doesn't have these yet.

| # | English | Chinese | Topic |
|---|---|---|---|
| 1 | `tutorial-01-flash-pico-mini.md` | `.zh.md` | Flashing rkfpv to the Pico Mini A (TF card) and B (NAND) |
| 2 | `tutorial-02-connect-configurator.md` | `.zh.md` | Modes, opening the configurator, tabs, saving, presets, CLI |
| 3 | `tutorial-03-radio-settings.md` | `.zh.md` | Channel, TX power per card, MCS / FEC / bitrate, 8812 best practice with test data |
| 4 | `tutorial-04-camera-settings.md` | `.zh.md` | video_mode, mirror/flip, encoder, exposure, colour, noise, IQ files |
| 5 | `tutorial-05-dvr-settings.md` | `.zh.md` | Card format (ext4), recording settings, arm trigger, download |
| 6 | `tutorial-06-osd.md` | `.zh.md` | OSD tab, elements, data sources, OSD in recordings |
| 7 | `tutorial-07-blackbox-mavlink.md` | `.zh.md` | Wiring, MAVLink, radio commands, Betaflight blackbox, Gyroflow |
| 8 | `tutorial-08-wifi-hotspot.md` | `.zh.md` | Hotspot mode, phone access, limits, 8812CU note |

Screenshots and video beats: `tutorial-shot-list.md`.

## Before publishing
- Take the screenshots / photos in the shot list into `/img/tutorial/`.
- Re-check against the final alpha.1 release: image names, any setting that changed.
- If the "link" OSD element (MCS / FEC / TX power, branch `osd-link`) is merged before publishing, add it to part 6's element table.
- If `slice_bytes 1300` becomes the default, simplify parts 3 and 4.

## Possible follow-ups
- Troubleshooting: full-frame freezes vs black screens, brownouts (VBUS ADC logging), purple corners outdoors (IR leak).
- Ground stations: PixelPilot, CoreELEC stick, Linux PC.
- Your own link keys.
