---
title: "rkfpv 教程 7：黑匣子和 MAVLink"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 7
---

# rkfpv 教程 7：黑匣子和 MAVLink

天空端和飞控有两种连接方式：

- **MAVLink**（UART3）：双向遥测，给 OSD 提供数据，并通过无线传给地面站。
- **Betaflight 黑匣子**（UART4）：板子把飞控的黑匣子日志存在每段录像旁边。可以用来做 Gyroflow 增稳、调参，而且不用多接线就能给 OSD 提供电池和飞行模式。

可以只用一种，也可以两种都用。这一篇讲接线、飞控设置和 rkfpv 设置。

**需要准备**

- 飞控上有空闲的 UART（每种连接一个）
- 烙铁和细线
- 配置工具（第 2 篇），自测还要 `adb`

**这一篇讲**

- Pico Mini 上用哪些针脚
- 设置 MAVLink 遥测，以及无线命令开关
- 设置 Betaflight 黑匣子，先做回环自测
- 黑匣子怎么给 OSD 提供数据、怎么触发录像

## 接线

所有信号脚都是 **3.3 V**。针脚编号从 USB 口旁边的 1 号脚（VBUS）开始，沿一边往下，再沿另一边往上。**焊之前请对照 Luckfox 引脚图上的 GPIO 名称确认。**

| 连接 | 板子针脚（Pico Mini） | 接到 |
|---|---|---|
| MAVLink TX | **12 号脚**（UART3 TX，GPIO1_D0） | 飞控 UART 的 **RX** |
| MAVLink RX | **13 号脚**（UART3 RX，GPIO1_D1） | 飞控 UART 的 **TX** |
| 黑匣子 RX | **10 号脚**（UART4 RX，GPIO1_C4） | 飞控黑匣子 UART 的 TX |
| GND | 2 号或 21 号脚 | 飞控 GND |

黑匣子只需要**一根信号线**（飞控 TX → 板子 RX）加地线。

![Mini 排针，标出 UART3、UART4 和 GND](/img/tutorial/07-pins.jpg)
<!-- SHOT 07-pins: close-up photo of the Mini header, pins 10, 12, 13 and GND labelled, wires to the FC -->

## MAVLink 遥测

**飞控上：** 把一个空闲 UART 设成 **MAVLink**，波特率 **115200**。

- **ArduPilot：** `SERIALn_PROTOCOL = 2`（MAVLink2），`SERIALn_BAUD = 115`。
- **INAV / Betaflight：** Ports 页把这个 UART 的遥测设成 MAVLink，115200。

**天空端上（Telemetry / 遥测页）：**

| 设置 | 默认值 | 作用 |
|---|---|---|
| `telemetry_enabled` | true | MAVLink 通过无线传到地面站 |
| `baud` | 115200 | 飞控 UART 的波特率，必须和飞控一致 |
| `mav_request_hz` | 2 | 向 ArduPilot / PX4 请求 OSD 要的电池和遥控消息（它们只在被请求时才发） |
| `remote_enabled` | **false** | 地面站通过无线发 `fpv` 命令（见下文） |

`telemetry_enabled` 和 `baud` 是 **link** 设置：会影响无线链路，地面站要相应设置。

![Telemetry 页](/img/tutorial/07-telemetry.png)
<!-- SHOT 07-telemetry: Telemetry tab with telemetry_enabled true, baud 115200, remote_enabled false and its description -->

### 无线命令（`remote_enabled`）

`remote_enabled = true` 时，可以在飞行中从地面改设置（Linux 地面站上的 `gs/fpv_air.py`）。它**默认关闭**是有原因的：镜像用的是 OpenIPC **公开的**默认密钥，范围内的任何人都能发命令。用默认密钥打开时会弹出警告。

即使打开，无线上也只接受无害的命令：`get`、`status`、`log`、`set`、`restart`、`version`、开始 / 停止录像，以及状态查询。格式化、删除、安装 IQ 文件、自测一律拒绝。**只有换成自己的密钥后才打开**（第 3 篇）。

MSP 遥测（Betaflight / INAV 的 MSP）暂不支持。

## Betaflight 黑匣子

### 第 1 步：回环自测（不用接飞控）

用一根跳线连接 **10 号和 11 号脚**（UART4 的 RX 和 TX，两个脚相邻）。板子接 USB，然后：

```sh
adb shell fpv blackbox selftest
```

板子从 TX 发出 Betaflight 格式的日志，从 RX 收回来逐字节比较，依次测 1、1.5、2 Mbaud。每个波特率都应该显示 **pass**；高波特率失败的话，`blackbox_baud` 就用通过的最高那一档。**测完拔掉跳线。**

自测只能在 USB 线上跑，网页和热点上不行。

### 第 2 步：Betaflight

1. **Ports 页：** 把一个空闲 UART 设成 **Blackbox logging**，波特率和 `blackbox_baud` 相同（默认 1500000）。这个 UART 不要同时开 MSP。
2. **Blackbox 页：** Logging device 选 **Serial port**（`blackbox_device = SERIAL`）。采样率 1–2 kHz，例如 8 kHz 陀螺仪用 `blackbox_sample_rate = 1/4`。
3. **CLI：** `set blackbox_mode = NORMAL`（只在解锁时记录）。用 `ALWAYS` 的话，飞控一上电就发日志头，那时板子还没启动完，整段日志都会丢。
4. 给 OSD 用：同时记录 **Battery** 和 **RSSI**（`set blackbox_disable_bat = OFF`、`set blackbox_disable_rssi = OFF`），然后 `save`。

![Betaflight 的 Ports 和 Blackbox 页](/img/tutorial/07-betaflight.png)
<!-- SHOT 07-betaflight: Betaflight Configurator: Ports tab with the UART set to Blackbox logging at 1500000, and the Blackbox tab with Serial port selected -->

### 第 3 步：rkfpv

在 DVR 页设置，或者：

```sh
fpv set blackbox 1 blackbox_baud 1500000
fpv set dvr 1                 # 只有在录像时才保存日志
fpv restart video
```

| 设置 | 默认值 | 作用 |
|---|---|---|
| `blackbox` | 0 | 把黑匣子存成 `rec_SSSS_NN.bbl`，放在录像旁边 |
| `blackbox_baud` | 1500000 | 和飞控黑匣子 UART 相同 |
| `blackbox_osd` | 1 | 从日志给 OSD 提供数据：电压、电流、mAh、RSSI、飞行模式 |

![DVR 页的黑匣子设置](/img/tutorial/07-blackbox-settings.png)
<!-- SHOT 07-blackbox-settings: DVR tab, blackbox = 1, blackbox_baud 1500000, blackbox_osd 1; file list showing a .mp4 with its .bbl -->

### 飞行中会发生什么

- **每次解锁开一个新录像文件**，日志和录像同时开始：一次飞行 = 一个 `.mp4` + 一个 `.bbl` + 一个 `.sync`（日志在录像里的时间偏移，给 Gyroflow 用）。
- `dvr_trigger = arm`（第 5 篇）时，只在解锁期间录像，再加 `dvr_arm_tail` 秒。
- 日志每 2 秒写一次卡，突然断电最多丢约 2 秒。
- 没在录像时（没插卡、录像关闭），日志**不保存**。

用 `fpv blackbox status` 检查：解锁时显示 `logging`。上锁后，DVR 页里会出现和录像同名的 `.bbl`，可以先在 Blackbox Explorer 里打开看看。

### 用黑匣子给 OSD 提供遥测

很多 Betaflight 飞机只有两个串口：一个接接收机，一个接黑匣子，没有空的给 MAVLink。`blackbox_osd = 1` 时，板子一边保存日志一边解码，每秒 5 次把电池电压、电流、mAh、RSSI 和飞行模式发给 OSD，不用多接线。

有两点要知道：

- 数据**只在解锁时有**（`blackbox_mode = NORMAL`），上锁后 OSD 显示 **NO FC DATA**。
- mAh 是板子按电流累计算出来的，每次解锁从 0 开始。

如果 UART3 上的 MAVLink 也在给 OSD 提供数据，设 `blackbox_osd 0`，免得两边抢着更新。

### Gyroflow

把 `.mp4` 和同名的 `.bbl` 拖进 Gyroflow，用 `.sync` 文件里的 `offset_ms` 作为初始偏移，再让 Gyroflow 自动同步细调。Gyroflow 还需要这颗镜头的标定文件。

## 检查清单

- [ ] 10 / 12 / 13 号脚和 GND 的接线已对照引脚图
- [ ] MAVLink：飞控 UART 115200，OSD 上有飞控数据
- [ ] `remote_enabled` 保持关闭（或只在用自己的密钥时打开）
- [ ] 黑匣子：自测通过，Betaflight 设为 Serial + `NORMAL`，`blackbox 1`，`dvr 1`
- [ ] 测试解锁一次：录像旁边出现 `.bbl`

**下一篇：** [第 8 篇：WiFi 热点模式](tutorial-08-wifi-hotspot.zh.md)
