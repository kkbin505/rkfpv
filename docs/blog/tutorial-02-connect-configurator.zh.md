---
title: "rkfpv 教程 2：天空端连接配置工具"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 2
---

# rkfpv 教程 2：天空端连接配置工具

第 1 篇刷好了 rkfpv。这一篇连上板子，熟悉一下**配置工具（configurator）**。它是一个 Betaflight 风格的网页，所有设置都在这里改。后面每一篇都要用它，值得先把它摸熟。

**需要准备**

- 第 1 篇刷好的 RV1103 板子
- USB-C 数据线，电脑上装 **Chrome 或 Edge**
- 天空端的 WiFi 网卡**先拔掉**

**这一篇讲**

- 板子的三种模式：FPV、调试、热点
- 打开配置工具的三种方法
- 每个页面是干什么的
- 怎么保存，**live / restart / link** 标签是什么意思

## 三种模式

板子只有一个 USB-C 口：飞的时候接 WiFi 网卡，桌上调试时接电脑。上电时它自己判断是哪一种：

| 模式 | 怎么进入 | 做什么 |
|---|---|---|
| **FPV** | 上电时 USB 口**没接电脑** | WiFi 网卡发射视频和遥测 |
| **调试（debug，USB）** | 上电时**接着电脑** | 不开图传；板子在 **http://10.0.0.1/** 上是一个小网络设备 |
| **热点（hotspot）** | FPV 模式下、插着网卡时**按住 BOOT 2 秒** | WiFi 网卡变成热点，手机连上来用（第 8 篇） |

上电后板子**最多等 10 秒**找电脑，找不到才开 FPV。所以在桌上调试时：拔掉 WiFi 网卡，板子插电脑，等一下。

> **射频安全：** 每次进入 FPV 或热点模式，WiFi 网卡都会发射。网卡的每个天线口没接天线时绝对不要上电，空载发射几秒钟就可能烧坏功放。

## 打开配置工具的三种方法

界面都是同一个，只是连接方式不同：

| | 怎么打开 | 什么时候用 |
|---|---|---|
| **板子自带的网页**（最简单） | 板子插 USB → 打开 **http://10.0.0.1/** | 不用上网，永远能用；网页随固件一起，版本一定一致 |
| **网页版** | https://kkbin505.github.io/rkfpv/app/ → 选 **Network (USB cable / WiFi)** 或 **USB**（WebUSB）→ **Connect** | 网上的新版界面；安卓手机也能用 |
| **电脑版** `rkfpvconf.py` | `python3 configurator/rkfpvconf.py`（要 Python 3.8+ 和 `adb`） | 开发用：安装脚本、用 ffplay 看预览 |

这个系列用板子自带的网页。插上 USB 线后电脑上会多一个网卡，板子用 DHCP 给它分配地址（10.0.0.10–50）。不给网关和 DNS，所以电脑原来的上网不受影响，`adb` 也照常能用。

![通过 USB 连上配置工具，Status 页](/img/tutorial/02-status.png)
<!-- SHOT 02-status: desktop, http://10.0.0.1/ Status tab after connecting; highlight the mode badge (Debug), firmware version, temperature, memory -->

## 各个页面

| 页面 | 做什么 | 哪一篇 |
|---|---|---|
| **Status（状态）** | 模式、固件版本、码流和无线概况、温度、内存；**Boot mode（开机模式）**；热点名称和密码 | 2、8 |
| **Live（实时）** | 大画面实时预览，下面是常用的画质滑块 | 4 |
| **Video（视频）** | 码率、码率控制、关键帧间隔、slice | 3、4 |
| **OSD** | 拖动摆放 OSD | 6 |
| **Camera（摄像头）** | 分辨率和帧率（`video_mode`）、镜像和翻转 | 4 |
| **Image（画质）** | 画质调节：曝光、颜色、降噪、IQ 文件 | 4 |
| **Radio（无线）** | 信道、发射功率、MCS、FEC、link ID | 3 |
| **Telemetry（遥测）** | MAVLink、飞控波特率、无线命令 | 7 |
| **DVR（录像）** | 录像状态、卡上的文件、录像和黑匣子设置 | 5、7 |
| **Presets（预设）** | 备份和恢复、现成的预设 | 本篇 |
| **Logs（日志）** | rkfpv、开机和内核日志（报 bug 用） | — |
| **CLI（命令行）** | 在板子上执行 `fpv` 命令 | 本篇 |

## 修改设置

设置页面是根据板子自己的参数表生成的，每一项都有简短说明，并显示默认值和允许范围。

1. 改一个值，**改过的项会变成橙色**。
2. 点 **Save（保存）**。板子先检查所有值，再写入；超出范围的值会被拒绝并说明原因。
3. **Revert（撤销）** 放弃没保存的修改。

![改过的设置变成橙色，Save 按钮](/img/tutorial/02-save.png)
<!-- SHOT 02-save: Video tab, bitrate changed (orange), the "1 unsaved change" bar with Save / Revert visible -->

每个设置后面的标签说明它**什么时候生效**：

| 标签 | 意思 |
|---|---|
| **live** | FPV 运行时立即生效（编码器设置、发射功率、MCS、FEC） |
| **restart** | 要重启视频；保存后会出现 **Restart** 按钮 |
| **link** | 信道、带宽、link ID、遥测：**地面站也必须改成一样**，否则断链 |
| **next boot** / **next hotspot** | 下次以这个模式启动时生效 |

调试模式下无线没在运行，所以无线设置会保存下来，下次 FPV 开机时用。

![设置标签：live、restart、link](/img/tutorial/02-tags.png)
<!-- SHOT 02-tags: Radio tab, close-up of a few rows showing the live / link tags and the "(default …)" hint -->

## 开机模式

Status 页有一个 **Boot mode（开机模式）** 开关：

- **Auto（自动，默认）**：没接电脑就 FPV，接了电脑就调试，和上面说的一样。
- **Always debug（总是调试）**：永远不开无线，适合长时间在桌上调。
- **Always FPV（总是 FPV）**：接着电脑也开 FPV。**这一项只能通过 USB 线设置**，热点上不行。

## 预览

板子接 USB 时，点右上角的 **▶ Preview（预览）**，侧边会出现实时画面，切换页面时一直在。它就是无线要发的那一路码流：同一个编码器、码率和 OSD，只是没有无线丢包。需要 Chrome 或 Edge，并且显卡支持 H.265 硬件解码；不支持时面板里会提示。Python 版配置工具可以另开一个预览窗口，用 CPU 解码。

![设置旁边的预览面板](/img/tutorial/02-preview.png)
<!-- SHOT 02-preview: desktop, Image tab open with the Preview panel showing live video on the right -->

## 预设和备份

**Presets（预设）** 页可以：

- **Save backup to PC（备份到电脑）**：所有设置存成一个 `.json` 文件。改设置前先备份一份。
- **Restore from file…（从文件恢复）**：先显示对比表（当前值 → 新值），每行一个勾选框，只写入勾选的项。
- 套用**预设**：Factory defaults（出厂设置）、**Bench**（桌面测试：所有网卡低功率）、**Long range**（远距离）、**Low latency**（低延迟）。

链路设置（信道、带宽、link ID、遥测）在恢复时**默认不勾选**，预设里也从来不包含它们，所以不会一不小心把自己的链路断掉。

## 命令行

配置工具里的每一项都对应板子上的一条 `fpv` 命令。可以在 **CLI（命令行）** 页里输入，也可以用 `adb shell`：

```sh
fpv status              # 模式、视频、无线、内存、温度
fpv get                 # 所有设置
fpv set bitrate 4000    # 改一项（一次改多项也可以）
fpv help
```

后面每一篇我都会在设置旁边写出对应的命令，知道要改什么时，用命令往往更快。

## 检查清单

- [ ] 板子在调试模式，http://10.0.0.1/ 能打开，Status 页显示 **Debug**
- [ ] 知道 **live / restart / link** 标签的意思
- [ ] 在 Presets 页备份了一份设置到电脑
- [ ] 可选：预览里能看到摄像头画面

**下一篇：** [第 3 篇：无线设置和 8812 最佳实践](tutorial-03-radio-settings.zh.md)
