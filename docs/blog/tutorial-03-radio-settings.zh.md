---
title: "rkfpv 教程 3：无线设置和 RTL8812 最佳实践"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 3
---

# rkfpv 教程 3：无线设置和 RTL8812 最佳实践

飞的时候画面能不能撑住，主要看无线设置。这一篇把 **Radio（无线）** 页过一遍，然后给出我用 8812 网卡测下来最好的设置，以及背后的数据。

**需要准备**

- 板子已连上配置工具（第 2 篇）
- 一个能收 OpenIPC / wfb-ng 的地面站：PixelPilot、OpenIPC / Radxa 地面站，或者一台 Linux 电脑

**这一篇讲**

- 信道、带宽、link ID 和密钥
- 8812AU、8812CU、8812EU 的发射功率，怎么换算成 dBm
- MCS、FEC 和码率预算
- 我自己飞的设置和原因

> **射频安全和合法性：** 网卡没接天线绝对不要上电。信道、带宽和发射功率要符合当地规定，这个得自己负责。rkfpv 的默认值（信道 161、发射功率 `auto`）没有按任何国家设置。

![Radio 页](/img/tutorial/03-radio-tab.png)
<!-- SHOT 03-radio-tab: desktop, Radio tab, whole form visible (channel … link_id), defaults loaded -->

## 信道、带宽和 link ID：必须和地面站一致

这三项带 **link** 标签。天空端改了，地面站也得改成一样，不然地面什么都收不到。

| 设置 | 默认值 | 说明 |
|---|---|---|
| `channel` | 161（5.805 GHz） | 必须是当地合法的信道。 |
| `width` | 20 MHz | **保持 20。** 40 MHz 把同样的功率摊到两倍带宽上，距离少大约 3 dB，我们的码率也用不到。 |
| `link_id` | 7669206 | 和 OpenIPC 一样。 |

默认值和 OpenIPC 一致。信道 161 加默认密钥，PixelPilot、OpenIPC / Radxa 地面站、Linux 电脑上的 `gs/gs_start.sh` 都是直接能用的。

### 密钥

rkfpv 自带的是 **OpenIPC 的默认密钥对，这个是公开的**：同信道的人都能看你的画面，也能伪造或干扰链路。桌上测试没问题，正式用请自己生成一对，见仓库里的 `docs/keys.md`（密钥原理看 [wfb-ng](https://github.com/svpcom/wfb-ng)）。**重新刷镜像会恢复默认密钥。**

## 发射功率：每种网卡一项，单位还不一样

rkfpv 按网卡的 USB ID 选驱动，所以每种网卡有自己的发射功率设置。只有你那块网卡对应的那项会生效，配置工具会标 **in use（使用中）**。

| 设置 | 网卡 | 单位 | `auto` = |
|---|---|---|---|
| `txpower_8812au` | RTL8812AU | 功率索引 1–63，每级约 0.5 dB（不是精确的 dBm） | 55（63 没散热会过热） |
| `txpower_8812cu` | RTL8812CU / 8822CU | **数值 ÷ 2 = dBm** | 40 = 20 dBm，芯片最大值 |
| `txpower_8812eu` | RTL8812EU | **数值 ÷ 2 = dBm** | 40 = 20 dBm；高功率电流很大 |

CU / EU 换算举例：30 → 15 dBm，36 → 18 dBm，40 → 20 dBm。

- **桌上先用低功率。** **Bench（桌面测试）** 预设把三项都设成 10。1 米距离满功率会让地面接收饱和，没风吹的网卡也会很烫。
- **飞行时功率也不是越高越好。** 高功率时网卡电流超过 1 A，5 V 供电不够硬的话每次发射电压都会往下掉，板子可能掉电重启。网卡用一个靠谱的 5 V BEC 单独供电。

我第一次正式飞用的是 8812CU、功率 36（18 dBm）、720p30，在树林里飞了大概 50–60 米，没什么大问题。现在 CU 我用 40。

发射功率是 **live**，飞行中也能改。

![发射功率和 in use 标签](/img/tutorial/03-txpower.png)
<!-- SHOT 03-txpower: Radio tab, the three txpower rows, highlight the "in use" tag on the row for the plugged-in card (FPV mode or after a flight) -->

## MCS、FEC 和码率

这三项是绑在一起的，当成一个决定来看。

**MCS（`mcs_index`）** 是调制方式。每降一级，需要的信号少大约 3 dB，但能传的数据也少：

| MCS | 原始速率（20 MHz，单流） | 可用的视频码率 |
|---|---|---|
| 0 | 6.5 Mbit/s | 约 2000–2500 kbit/s |
| 1 | 13 Mbit/s | FEC 8/16 时约 3800 kbit/s |
| 2 | 19.5 Mbit/s | FEC 8/16 时约 5500 kbit/s |
| 3 | 26 Mbit/s | 只适合近距离 |

**FEC（`fec_k` / `fec_n`）**：视频每 `fec_n` 个包一块发出去，其中 `fec_k` 个是数据，其余是恢复包。`fec_n` 个里随便收到 `fec_k` 个就能还原整块。

- **8/12**：占 1.5 倍空口时间，12 个里能丢 4 个。
- **8/16**：占 2 倍空口时间，16 个里能丢 **8 个**，连续丢包扛得住多了。

**码率预算：** 视频码率 × `fec_n` / `fec_k` 要宽裕地放进原始速率，我控制在 60% 以内，上表就是这么算的。超了画面也不会更清楚，只会让包在天空端排队然后被丢掉。

码率本身在 **Video（视频）** 页（`bitrate`，kbit/s）。

## 我飞的设置

| 设置 | 值 | 原因 |
|---|---|---|
| `width` | 20 | 比 40 MHz 多 3 dB |
| `mcs_index` | **1**（近距离可以 2） | MCS 1 比 MCS 2 需要的信号少约 3 dB |
| `fec_k` / `fec_n` | **8 / 16** | 扛得住连续丢包 |
| `bitrate`（Video 页） | MCS 1 用 **3800**；MCS 2 最高约 5500 | 8/16 下不超预算 |
| `stbc` / `ldpc` | 0 / 0 | 要两端都支持；我测试时都是关的，只能保证这个 |
| `slice_bytes`（Video 页） | **1300** | 一个包一个 slice：丢一个包只坏一条，不会整帧坏 |
| `gop`（Video 页） | 30 | 30 fps 每 1 秒一个关键帧，60 fps 每 0.5 秒一个 |
| 发射功率 | 桌上低功率；飞行时 CU/EU 36–40 | 见上文 |

```sh
fpv set mcs_index 1 fec_k 8 fec_n 16 bitrate 3800 stbc 0 ldpc 0 slice_bytes 1300 gop 30
```

`slice_bytes` 重启视频后生效，其他几项立即生效。

> **PixelPilot 和 slice：** PixelPilot 目前的正式版（v0.25.0）还显示不了多 slice 的码流，master 分支已经修了，但还没发版。用正式版的话先把 `slice_bytes` 设成 0。Radxa / Linux 地面站没这个问题。

![Radio 页填好推荐设置](/img/tutorial/03-recommended.png)
<!-- SHOT 03-recommended: Radio tab after entering MCS 1, FEC 8/16, STBC/LDPC 0, changed rows orange, before Save -->

![Video 页：码率和 slice_bytes](/img/tutorial/03-video-slices.png)
<!-- SHOT 03-video-slices: Video tab, bitrate 3800 and slice_bytes 1300 entered, highlight the slice_bytes description -->

## 背后的数据

我把天空端放在墙后面，用脚本轮流切各种组合：每种 30 秒，每种两遍，顺序随机。地面统计 **FEC 之后还有丢包的秒数**，每一秒在画面上就是一次花屏或卡顿。天空端网卡 RTL8812AU，`txpower_8812au` 40，648p60。

**中等信号**（RSSI 约 −77 dBm），30 秒里有丢包的秒数：

| MCS | FEC | 码率 | 丢包秒数 | 丢包率 |
|---|---|---|---|---|
| **1** | **8/16** | 3800 | **2.5** | 0.12% |
| 2 | 8/16 | 5500 | 6.5 | 0.23% |
| 1 | 4/8 | 3800 | 6.5 | 0.12% |
| 2 | 4/8 | 5500 | 12.5 | 0.29% |
| 1 | 8/12 | 5000 | 20.0 | 2.54% |
| 2 | 8/12 | 7500 | 23.5 | 1.13% |

**弱信号**（约 −83 dBm）：哪种设置都丢包，但 MCS 1 加 8/16 有丢包的秒数还是最少（30 秒里 17 秒，其他 26–29.5 秒）。

**强信号**（约 −66 dBm）：全都干净。所以这些设置只在信号边缘才拉开差距，而那恰恰是最需要的时候。

再说实际飞行：用 MCS 2、FEC 8/12、3500 kbit/s、每帧一个 slice 的时候，飞出去几米只要丢包，画面就**整帧卡住**。下一次飞 648p60，改成 MCS 2、FEC 8/16、3800 kbit/s 加 `slice_bytes 1300`，**一次整帧卡顿都没有了**。现在丢包只是一小条短暂的花屏，到下一个关键帧就好。

**说明：** 这只是一个地点、几块网卡、几次飞行。你的天线、机架、场地都不一样，当个起点就好，自己飞的时候把地面 `wfb_rx` 的统计留下来。地面网卡也要检查一下：我就发现过一块接收卡有一路天线是坏的。

## 检查清单

- [ ] 信道当地合法，**地面站一致**；带宽 20
- [ ] 按**你的**网卡类型设好发射功率（桌上用低功率）
- [ ] MCS 1、FEC 8/16、码率 3800（或近距离 MCS 2、最高 5500）
- [ ] `slice_bytes 1300`（PixelPilot 正式版用 0），然后重启视频
- [ ] 在人多的场地或打开无线命令时，用自己的密钥

**下一篇：** [第 4 篇：摄像头设置](tutorial-04-camera-settings.zh.md)
