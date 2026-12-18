---
title: "rkfpv 教程 8：WiFi 热点模式"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 8
---

# rkfpv 教程 8：WiFi 热点模式

在飞场上我不想再掏笔记本和 USB 线。**热点模式**下，天空端的 WiFi 网卡变成一个普通的 WiFi 热点：手机连上，浏览器里打开配置工具，改设置、看实时画面、下载录像。再按一次键就回到 FPV。

用 Mac 的话这也是唯一的入口：macOS 没有 RNDIS 驱动，第 2 篇的 USB 线网页在 Mac 上用不了。

**需要准备**

- 组装好的天空端，**天线接好**，FPV 模式（电池供电，不接电脑）
- **RTL8812AU 或 RTL8812EU** 网卡（8812CU 见下文）
- 手机上的 Chrome、Edge 或三星浏览器

**这一篇讲**

- 用 BOOT 键在 FPV 和热点之间切换
- 热点名称和密码在哪里看
- 热点上能做什么、不能做什么
- 热点设置：信道和国家

> **射频安全：** 热点用的是同一块网卡发射。天线要接好，并且**只用你天线所在频段的信道**，频段不对可能把网卡烧了。

## 切换到热点

1. 正常给天空端上电（FPV 模式）。
2. **按住 BOOT 2 秒。** 图传停止，网卡开启热点。
3. 回到 FPV：**再按住 BOOT 2 秒**。

热点没起来的话，板子会自己回到 FPV。

热点开着时**没有图传**：网卡同一时间只能干一件事。只在地面用，别在天上开。

![在组装好的天空端上按 BOOT](/img/tutorial/08-boot-press.jpg)
<!-- SHOT 08-boot-press: photo of a finger holding BOOT on the finished air unit (with antennas), for the video: count 2 seconds -->

## 热点名称和密码

第一次开机时，板子会生成热点名称 **rkfpv-XXXX** 和一个 12 位以上的随机密码。在这两个地方能看到：

- 通过 USB 线打开配置工具，**Status（状态）** 页；
- 或者 `adb shell fpv hotspot status`。

去飞场之前先存到手机里。

![Status 页的热点面板](/img/tutorial/08-status-hotspot.png)
<!-- SHOT 08-status-hotspot: Status tab over USB, WiFi hotspot panel with SSID rkfpv-XXXX and password (blur the real password), hotspot settings below -->

## 手机连接

1. 用密码连上 WiFi **rkfpv-XXXX**。
2. 浏览器里打开 **http://10.0.0.1/**。手机会不会自动弹出登录页（captive portal）我还没测过，直接输地址就行。
3. 配置工具会用手机布局打开：预览在上面，标签页在底部。

![手机通过热点打开配置工具](/img/tutorial/08-phone.png)
<!-- SHOT 08-phone: phone screenshot, configurator over the hotspot: preview on top, tab bar at the bottom, Status tab showing "hotspot on, 1 client" -->

## 热点上能做什么

| 能做 | 只能通过 USB 线 |
|---|---|
| 所有设置（Video、Camera、Image、Radio、Telemetry、DVR、OSD） | **Format card（格式化卡）** |
| 实时画面 | **Boot mode → Always FPV** |
| 下载和播放录像 | 安装脚本、黑匣子自测 |
| 预设、备份、日志、`fpv` 命令 | |

在热点上，只能用 USB 的按钮会变灰。

**录像：** **Download（下载）** 用手机浏览器保存，**Play（播放）** 在新标签页打开。`http://10.0.0.1/recordings` 是一个只有文件列表的轻量页面，在飞场回看炸机很方便。

![手机上的 DVR 页](/img/tutorial/08-phone-dvr.png)
<!-- SHOT 08-phone-dvr: phone screenshot, DVR tab file list with Play / Download -->

**在热点上改的无线设置**会保存下来，回到 FPV 时生效。改了信道或 link ID，地面站也要跟着改（第 3 篇）。

## 热点设置

在 Status 页热点面板下面，标签是 **next hotspot**，也就是下次开热点时生效：

| 设置 | 默认值 | 作用 |
|---|---|---|
| `hotspot_ssid` | rkfpv-XXXX（自动生成） | 热点名称 |
| `hotspot_pass` | 随机 | WPA2 密码，8–63 个字符 |
| `hotspot_channel` | 36 | 36–161 = 5 GHz；1 / 6 / 11 = 2.4 GHz。**选你天线所在的频段。** |
| `hotspot_country` | US | 两个字母的国家代码，决定哪些 5 GHz 信道可以开热点 |

把 `hotspot_country` 设成你所在的国家。有些国家的部分 5 GHz 信道不允许开热点，选了热点就起不来。

## RTL8812CU：暂时开不了 5 GHz 热点

我飞的就是这块卡，它**开不了 5 GHz 热点**（issue #16）：驱动不让在 36 信道上开 AP。6 信道（2.4 GHz）倒是能起来，但我的天线只有 5.8 GHz 的，往上面发 2.4 GHz 可能伤网卡，所以我没有做自动切 2.4 GHz。用 8812CU 的话，目前先用 USB 线（第 2 篇），要热点就换 8812AU / 8812EU。

## 检查清单

- [ ] 热点名称和密码已存好（USB 线上的 Status 页）
- [ ] 设好 `hotspot_country`；`hotspot_channel` 在你的天线频段内
- [ ] 按 BOOT 2 秒 → 手机连上 → http://10.0.0.1/ 能打开
- [ ] 再按 BOOT 2 秒 → 回到 FPV，地面站有画面

基础系列到这里就结束了。现在你手上有一个刷好固件、调好无线和画面的天空端，有录像、OSD 和飞控数据。接下来我会写排障：卡顿、黑屏和掉电重启怎么查。

**从头开始：** [第 1 篇：刷入 rkfpv](tutorial-01-flash-pico-mini.zh.md)
