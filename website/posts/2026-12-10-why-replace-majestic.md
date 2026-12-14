---
title: 为什么换掉 majestic：rkfpv 的技术路线
summary: 横移时画面错位，三个地面站表现一样，问题出在天空端。于是直接调用瑞芯微 SDK，自己写推流程序。
tags: 架构, 编码
---

rkfpv 的起点是一个很具体的问题：**横向平移时画面错位、撕裂**。PixelPilot、Linux、CoreELEC 三个地面站表现一样，说明问题出在天空端。

## majestic 是什么

majestic 是 OpenIPC 的推流程序，**闭源**，只发布各芯片平台的二进制。它把各家厂商 SDK 包了一层，用统一的 `majestic.yaml` 配置采集、ISP、编码和输出。FPV 模式下，它把码流写给 `wfb_tx`。

问题在于：编码器内部参数（wrap、slice、码率峰值等）只能改它开放的那些；出了问题也读不到源码排查。

既然只用一家芯片（瑞芯微），直接调用厂商 SDK 就行，majestic 这层可以去掉。代价是程序跟芯片绑定，RTSP、网页预览这些 FPV 用不上的功能也没了。

## 现在的架构

```
SC3336 ─► rkaiq(ISP) ─► RKMPI VI ─► VENC H.265 ─► rkfpv(RTP 封包) ─► UDP 127.0.0.1:5600
                                                                          │
飞控 ◄─UART3─► mavbridge ◄─UDP 14550/14551─►                             ▼
                                              wfb_tx / wfb_rx ─► RTL8812AU（monitor 模式注入）
```

| 层 | 原来（OpenIPC） | 现在 |
|---|---|---|
| 采集 + ISP + 编码 | majestic（闭源） | **rkfpv**（自写，调 RKMPI） |
| 编码参数 | `majestic.yaml` + `cli` | `/etc/rkfpv.conf` |
| 无线链路 | wfb-ng | wfb-ng（不变） |

地面端完全不用改：它照常接收 UDP 5600 上的 H.265 RTP。

## 默认参数

- 1280×720 @ 30fps，H.265 CBR 3500 kbps，GOP 30
- MCS 2（约 6 Mbps）下留足余量
- 默认关闭 wrap，先把相机端编码排除在撕裂原因之外；slice 拆分、intra refresh 可选

顺带一提，OpenIPC 原配置首次启动写入的是 8000 kbps、60fps，而 `wfb.yaml` 里 MCS 2、20 MHz、FEC 8/12 的实际可用带宽只有约 6 Mbps，**码率超出了链路能力**。

完整的路线图在仓库的 [docs/技术路线.md](https://github.com/kkbin505/rkfpv/blob/main/docs/技术路线.md)。
