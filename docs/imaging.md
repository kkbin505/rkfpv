# Outdoor exposure

The SC3336 IQ file is tuned for a security camera: auto-exposure protects
the shadows (`StrategyMode = LOWLIGHT`), overexposure control and DRC are
off, and the gamma curve is fixed. Outdoors, with rkfpv's default
`isp_metering = bottom_strong` exposing for the ground, the sky and sunlit
gaps between trees clip.

These settings change that. All of them default to `iq` (the IQ file's own
value, no change), apply live (`fpv set ...`, or the configurator's Image
tab), and log each call in `fpv log rkfpv`.

| Setting | Values | What it does |
|---|---|---|
| `isp_ev` | iq, -100..100 | AE target bias in %. Negative = darker. |
| `isp_ae_strategy` | iq, highlight, lowlight | What auto-exposure protects: `highlight` keeps bright areas from clipping. |
| `isp_oe_ctrl` | iq, off, 1..100 | Lowers exposure when much of the picture clips. 50 = the IQ file's strength. |
| `isp_drc` | iq, off, 1..100 | Local tone mapping: holds bright areas back and lifts shadows in the same frame. High values can add noise in shadows and halos at edges. |
| `isp_gamma` | iq, 0..100 | Gamma coefficient: lower = flatter, more highlight detail. Going back to `iq` needs `fpv restart video`. |

The mapping from 1..100 to rkaiq's own parameters is a first guess, kept in
one place in `src/isp.c` (`apply_outdoor`):

- `isp_oe_ctrl n`: overexposure `StrBias = (n - 50) * 2` %;
- `isp_drc n`: DRC gain `1 + 3n/100` (1..4), highlight strength `n/100`;
- `isp_gamma n`: `rk_aiq_uapi2_setGammaCoef(n, 0)`.

At start rkfpv logs the IQ file's values (`isp: IQ AE evbias ...`,
`isp: IQ DRC ...`), including which DRC API the ISP answered.

## Outdoor test

Same place and route for every clip, DVR on, sky and shaded ground in the
picture:

| Clip | Settings |
|---|---|
| A | defaults |
| B | `fpv set isp_ae_strategy highlight isp_ev -30` |
| C | B, plus `fpv set isp_drc 50` |
| D | C, plus `fpv set isp_oe_ctrl 50 isp_gamma 60` |

Back to the defaults:
`fpv set isp_ev iq isp_ae_strategy iq isp_drc iq isp_oe_ctrl iq isp_gamma iq`
(then `fpv restart video` for the gamma).

For each clip, compare the share of clipped pixels and how bright the ground
stays, and judge it by eye. The best combination becomes the new default.
