# Outdoor exposure

The SC3336 IQ file is tuned for a security camera: auto-exposure protects
the shadows (`StrategyMode = LOWLIGHT`), overexposure control (highlight
compensation) and DRC are off, and the gamma curve is fixed. Outdoors, with rkfpv's default
`isp_metering = bottom_strong` exposing for the ground, the sky and sunlit
gaps between trees clip.

These settings change that. All of them default to `iq` (the IQ file's own
value, no change), apply live (`fpv set ...`, or the configurator's Image
tab), and log each call in `fpv log rkfpv`.

| Setting | Values | What it does |
|---|---|---|
| `isp_ev` | iq, -100..100 | AE target bias in %. Negative = darker. |
| `isp_ae_strategy` | iq, highlight, lowlight | What auto-exposure protects: `highlight` keeps bright areas from clipping. |
| `isp_drc` | iq, off, 1..100 | Local tone mapping: holds bright areas back and lifts shadows in the same frame. High values can add noise in shadows and halos at edges. |
| `isp_gamma` | iq, 10..50 | Gamma x0.1: 22 = 2.2, close to the IQ curve. Higher = brighter shadows, flatter; lower = darker, more contrast. Going back to `iq` needs `fpv restart video`. |

The mapping to rkaiq's own parameters is kept in one place in `src/isp.c`
(`apply_outdoor`):

- `isp_drc n`: DRC gain `1 + 3n/100` (1..4), highlight strength `n/100` (first guess);
- `isp_gamma n`: `rk_aiq_uapi2_setGammaCoef(n / 10, 0)`, a real gamma exponent
  (board test: 1.0 very dark, 2.0 a little darker than the IQ curve, 3.0 brighter).

Highlight and backlight compensation (`isp_hlc`, `isp_blc`) are the AE's
`OverExpCtrl` and `BackLightCtrl`: `isp_hlc n` = overexposure control on with
`StrBias n` (read back on the board). There is no separate overexposure
setting: an earlier `isp_oe_ctrl` wrote the same field and silently turned
highlight compensation off whenever `isp_ev` or `isp_ae_strategy` changed.
`isp_blc` applies on `fpv restart`: switched off live, the picture stayed
brighter (top of the picture 52 instead of 43) until the video restarted.

At start rkfpv logs the IQ file's values (`isp: IQ AE evbias ...`,
`isp: IQ DRC ...`), including which DRC API the ISP answered.

## Color space

The stream is tagged BT.709, full range. The stock IQ file converts RGB to YUV
with the BT.601 matrix, so rkfpv sets BT.709 full range at every start,
whatever the IQ file's `csm` block says. The log has the value before and
after (`isp: color space ... -> ...`); after must be `BT.709 full (2)`.

## Outdoor test

Same place and route for every clip, DVR on, sky and shaded ground in the
picture:

| Clip | Settings |
|---|---|
| A | defaults |
| B | `fpv set isp_ae_strategy highlight isp_ev -30` |
| C | B, plus `fpv set isp_drc 50` |
| D | C, plus `fpv set isp_gamma 26` |

Back to the defaults:
`fpv set isp_ev iq isp_ae_strategy iq isp_drc iq isp_gamma iq`
(then `fpv restart video` for the gamma).

For each clip, compare the share of clipped pixels and how bright the ground
stays, and judge it by eye. The best combination becomes the new default.
