---
title: "rkfpv 教程 4：摄像头设置"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 4
---

# rkfpv 教程 4：摄像头设置

链路通了，接下来把画面调好看。这一篇讲分辨率和帧率、画面方向、编码器，还有画质设置：曝光、颜色、降噪。它们在 **Camera（摄像头）**、**Video（视频）**、**Image（画质）** 和 **Live（实时）** 这几个页面里。

**需要准备**

- 板子插着 USB，配置工具已打开（第 2 篇）
- 接好 SC3336 摄像头
- 打开 **▶ Preview（预览）**，改一下就能马上看到效果

**这一篇讲**

- `video_mode` 怎么选：720p30、1080p30、1296p30 还是 648p60
- 摄像头倒装时的镜像和翻转
- 编码器设置：码率、关键帧间隔、slice
- 适合 FPV 的曝光：短曝光，按地面测光
- IQ 文件，以及怎么恢复出厂

## 分辨率和帧率（Camera 页）

一个 `video_mode` 同时管分辨率和帧率：

| `video_mode` | 画面 | 说明 |
|---|---|---|
| **720p30**（默认） | 1280x720，30 fps | 全画幅读出，稳妥 |
| 1080p30 | 1920x1080，30 fps | 同样画质需要更高码率 |
| 1296p30 | 2304x1296，30 fps | 传感器全分辨率 |
| **648p60** | 1152x648，60 fps | 传感器 2x2 合并模式，**延迟更低**（桌面实测约 50–60 ms，30 fps 约 70 ms） |
| custom | 自己设 `size` / `fps` / `sensor` | 实验用 |

648p60 还标着实验性，但我已经在 Mini 上飞过了：画面比 720p 稍软，运动顺滑很多。后来换回 720p30，明显感觉没那么流畅。代价是传感器做不到 60 fps 和 1080p 录像同时开（第 5 篇），眼镜里顺滑和录像清晰只能二选一。

`video_mode` 是 **restart** 设置，保存后点 **Restart**。

```sh
fpv set video_mode 648p60 && fpv restart video
```

组合不合法时，rkfpv 会退回 1280x720 30 fps，并在日志里写原因（`fpv log rkfpv`），保证总有画面。

![Camera 页的 video_mode](/img/tutorial/04-camera-tab.png)
<!-- SHOT 04-camera-tab: Camera tab, video_mode dropdown open showing 720p30 / 1080p30 / 1296p30 / 648p60 / custom; mirror and flip below -->

### 镜像和翻转

默认摄像头是正装的。画面倒过来了，就把 `mirror` 和 `flip` **都**设成 1，两个一起就是转 180°。

## 编码器（Video 页）

| 设置 | 默认值 | 作用 |
|---|---|---|
| `bitrate` | 3500 kbit/s | 视频码率，要在第 3 篇的无线预算以内（MCS 1、FEC 8/16 时 3800）。 |
| `rc` | cbr | 恒定码率对无线最好预测，别动。 |
| `gop` | 30 | 关键帧间隔（帧）。30 = 30 fps 时 1 秒，60 fps 时 0.5 秒。丢包后要到下一个关键帧画面才完全恢复，GOP 越短恢复越快，画质会差一点。 |
| `slice_bytes` | 0 | **设成 1300**（第 3 篇）：丢一个包只坏一条，不会整帧坏。 |
| `stat_time` | 1 秒 | 码率控制窗口，越短码率峰值越小。 |

## 曝光：FPV 最要紧的设置（Image 页）

SC3336 的 IQ 文件（传感器调校文件）是给安防摄像头做的，曝光最长到 30 ms，快速转弯时**运动模糊**很严重。FPV 要短一些：

| 设置 | 推荐 | 原因 |
|---|---|---|
| `isp_exp_max` | **2–8 ms**（IQ：30） | 运动模糊少；暗光下更暗、噪点更多，傍晚往 8 靠 |
| `isp_metering` | `bottom_strong`（默认），或 `bottom` | 按地面曝光，天空再亮地面也不会黑 |
| `isp_hlc` | 50（默认） | 高光补偿：配合底部测光压住天空 |
| `isp_ev` | iq；户外试 −30 | 曝光补偿，负值更暗 |
| `isp_ae_strategy` | iq；户外试 `highlight` | `highlight` 防止天空和阳光照到的地方过曝 |
| `isp_drc` | iq；试 30–60 | 局部色调映射：同一帧里提亮暗部、压住亮部 |

用默认设置，我头几次在户外飞都**过曝**：逆光的天空和太阳一片白，地面倒是正常。我自己试过管用的：

- 阴天对着默认设置一组一组比，`isp_ae_strategy highlight` + `isp_drc 60`（`isp_hlc` 保持 50）把过曝面积从大约 12% 降到 7%，地面亮度基本没变。
- 另一个阴天只把 `isp_metering` 从 `bottom_strong` 改成 `bottom`，肉眼看更好。

这两组还没改成默认，想再多飞几次确认。大家可以自己试试，看哪个顺眼。

Image 页的设置都是 **live**：拖滑块，预览一两帧就变。先调 `isp_exp_max`，天空过曝再调后面几项。

![Image 页曝光部分](/img/tutorial/04-image-exposure.png)
<!-- SHOT 04-image-exposure: Image tab, Exposure section with isp_exp_max set to 6, isp_metering bottom_strong, preview visible on the right -->

**不要**把 `isp_blc`（背光补偿）和高光补偿一起开：它会顶掉测光设置，让四分之一的画面过曝。

顺便说一句：我这颗摄像头每一帧左下角都有一块紫色的斑，估计是镜头边上漏光，调设置是调不掉的。先看看自己的摄像头有没有，别冤枉了参数。

## 颜色和降噪

- **Picture（画面）**：`isp_brightness`、`isp_contrast`、`isp_saturation`、`isp_hue`（128 = 不变）、`isp_sharpness`，还有白平衡 `isp_wb`（auto、daylight、cloudy…）。
- **Noise & detail（降噪和细节）**：空域和时域降噪**默认都关**。时域降噪（3DNR）快速运动时会拖影、重影，FPV 最怕这个。夜里噪点太多，可以轻轻开一点空域降噪。
- **去雾** `isp_dehaze`：不在雾霾里飞就保持 iq。

每个设置都有一个 **iq** 值，意思是"用 IQ 文件自己的值"。设回 `iq` 就等于撤销修改。

## Live 页

**Live（实时）** 页是大画面预览，下面放着最常用的滑块。凭眼睛调最快：摄像头对着窗外，调曝光和颜色，看着舒服就行。

![Live 页和滑块](/img/tutorial/04-live-tab.png)
<!-- SHOT 04-live-tab: Live tab, big preview of an outdoor scene through a window, sliders below -->

## IQ 文件

Image 页最下面可以下载 IQ 文件、上传改过的版本、在**出厂**和你的版本之间切换（`iq_dir`），还能回滚到以前的版本。自己的 IQ 文件加载失败时，rkfpv 会**自动退回出厂文件**，改坏了也不会没画面。一般用不到它，上面这些设置日常够用了。

![IQ 文件部分](/img/tutorial/04-iq.png)
<!-- SHOT 04-iq: Image tab, IQ file section with stock / custom switch, upload, history -->

## 一个不错的起点

```sh
fpv set video_mode 648p60 isp_exp_max 6 isp_metering bottom_strong
fpv set bitrate 3800 gop 30 slice_bytes 1300
fpv restart video
```

然后去户外录一小段（第 5 篇），天空过曝再调 `isp_ev` / `isp_ae_strategy` / `isp_drc`。

## 检查清单

- [ ] 选好 `video_mode`（720p30 稳妥，648p60 延迟低）
- [ ] 画面方向正确（`mirror` + `flip`）
- [ ] `isp_exp_max` 2–8 ms
- [ ] 降噪关闭或很轻
- [ ] 码率在第 3 篇的无线预算以内

**下一篇：** [第 5 篇：录像设置](tutorial-05-dvr-settings.zh.md)
