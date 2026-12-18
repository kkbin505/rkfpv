---
title: "rkfpv 教程 7：黑匣子和 MAVLink"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 7
---

# rkfpv 教程 7：黑匣子和 MAVLink

天空端和飞控有两种连法：

- **MAVLink**（UART3）：双向遥测，给 OSD 提供数据，也通过无线传给地面站。
- **Betaflight 黑匣子**（UART4）：板子把飞控的黑匣子日志存在每段录像旁边，给 Gyroflow 和调参用；同时边收边解码，给 OSD 提供电池和飞行模式。

为什么要搞黑匣子？因为我的飞控只有两个串口，一个接 ELRS 接收机，一个接黑匣子，没有空的给 MAVLink 了。那就让天空端去读黑匣子，用本来就有的那根线，OSD 上就有电压、RSSI 和飞行模式了。

两种可以只用一种，也可以都用。

**需要准备**

- 飞控上有空闲的 UART（每种连接一个）
- 烙铁和细线
- 配置工具（第 2 篇），自测还要 `adb`

**这一篇讲**

- Pico Mini 上用哪些针脚
- MAVLink 遥测，以及无线命令开关
- Betaflight 黑匣子，先做回环自测
- 黑匣子怎么给 OSD 提供数据、怎么触发录像

## 接线

所有信号脚都是 **3.3 V**。针脚编号从 USB 口旁边的 1 号脚（VBUS）开始，沿一边往下，再沿另一边往上。**焊之前对照 Luckfox 引脚图上的 GPIO 名称确认一遍。**

| 连接 | 板子针脚（Pico Mini） | 接到 |
|---|---|---|
| MAVLink TX | **12 号脚**（UART3 TX，GPIO1_D0） | 飞控 UART 的 **RX** |
| MAVLink RX | **13 号脚**（UART3 RX，GPIO1_D1） | 飞控 UART 的 **TX** |
| 黑匣子 RX | **10 号脚**（UART4 RX，GPIO1_C4） | 飞控黑匣子 UART 的 TX |
| GND | 2 号或 21 号脚 | 飞控 GND |

黑匣子只要**一根信号线**（飞控 TX → 板子 RX），再加一根地线。

![Mini 排针，标出 UART3、UART4 和 GND](/img/tutorial/07-pins.jpg)
<!-- SHOT 07-pins: close-up photo of the Mini header, pins 10, 12, 13 and GND labelled, wires to the FC -->

## MAVLink 遥测

**飞控上：** 把一个空闲 UART 设成 **MAVLink**，波特率 **115200**。

- **ArduPilot：** `SERIALn_PROTOCOL = 2`（MAVLink2），`SERIALn_BAUD = 115`。
- **INAV / Betaflight：** Ports 页里这个 UART 的遥测选 MAVLink，115200。

**天空端上（Telemetry / 遥测页）：**

| 设置 | 默认值 | 作用 |
|---|---|---|
| `telemetry_enabled` | true | MAVLink 通过无线传到地面站 |
| `baud` | 115200 | 飞控 UART 的波特率，必须和飞控一致 |
| `mav_request_hz` | 2 | 向 ArduPilot / PX4 请求 OSD 要的电池和遥控消息（它们只在被请求时才发） |
| `remote_enabled` | **false** | 地面站通过无线发 `fpv` 命令（见下文） |

`telemetry_enabled` 和 `baud` 是 **link** 设置，地面站要跟着改。

![Telemetry 页](/img/tutorial/07-telemetry.png)
<!-- SHOT 07-telemetry: Telemetry tab with telemetry_enabled true, baud 115200, remote_enabled false and its description -->

### 无线命令（`remote_enabled`）

`remote_enabled = true` 时可以从地面改设置（Linux 地面站上的 `gs/fpv_air.py`）。它**默认关**是故意的：镜像里用的是 OpenIPC **公开的**默认密钥，范围内谁都能发命令。用默认密钥打开会弹警告。

就算打开了，无线上也只收无害的命令：`get`、`status`、`log`、`set`、`restart`、`version`、开始 / 停止录像，以及状态查询。格式化、删除、装 IQ 文件、自测一律拒绝。**换成自己的密钥再打开**（第 3 篇）。

MSP（Betaflight / INAV 的 MSP）暂时不支持。

## Betaflight 黑匣子

### 第 1 步：回环自测（不用接飞控）

先做这一步，免得出问题时不知道是线的问题还是飞控的问题。用跳线把 **10 号和 11 号脚**（UART4 的 RX 和 TX，两个脚挨着）连起来，板子接 USB：

```sh
adb shell fpv blackbox selftest
```

板子从 TX 发 Betaflight 格式的日志，从 RX 收回来逐字节比较，依次测 1、1.5、2 Mbaud。每一档都应该是 **pass**；高的那档不过，`blackbox_baud` 就用通过的最高一档。**测完记得拔掉跳线。**

自测只能在 USB 线上跑，网页和热点上不行。

### 第 2 步：Betaflight

细节看 [Betaflight 官方文档](https://betaflight.com/docs/wiki)，这里只说和 rkfpv 有关的：

1. **Ports 页：** 空闲 UART 设成 **Blackbox logging**，波特率和 `blackbox_baud` 一样（默认 1500000）。这个口别再开 MSP。
2. **Blackbox 页：** Logging device 选 **Serial port**（`blackbox_device = SERIAL`）。采样率 1–2 kHz，比如 8 kHz 陀螺仪用 `blackbox_sample_rate = 1/4`。
3. **CLI：** `set blackbox_mode = NORMAL`（只在解锁时记录）。用 `ALWAYS` 的话飞控一上电就发日志头，这时候板子还没启动完，整段日志都丢了。
4. **给 OSD 用，要记录 Battery 和 RSSI**：`set blackbox_disable_bat = OFF`、`set blackbox_disable_rssi = OFF`，然后 `save`。我在这里踩过坑：我的日志原来只记了陀螺仪和加速度计，OSD 上一直没有电压，打开这两项才有。

![Betaflight 的 Ports 和 Blackbox 页](/img/tutorial/07-betaflight.png)
<!-- SHOT 07-betaflight: Betaflight Configurator: Ports tab with the UART set to Blackbox logging at 1500000, and the Blackbox tab with Serial port selected -->

### 第 3 步：rkfpv

在 DVR 页设置，或者：

```sh
fpv set blackbox 1 blackbox_baud 1500000
fpv set dvr 1                 # 只有在录像时才保存 .bbl 文件
fpv restart video
```

| 设置 | 默认值 | 作用 |
|---|---|---|
| `blackbox` | 0 | 读黑匣子，存成 `rec_SSSS_NN.bbl` 放在录像旁边 |
| `blackbox_baud` | 1500000 | 和飞控黑匣子 UART 相同 |
| `blackbox_osd` | 1 | 从日志给 OSD 提供数据：电压、电流、mAh、RSSI、飞行模式 |

![DVR 页的黑匣子设置](/img/tutorial/07-blackbox-settings.png)
<!-- SHOT 07-blackbox-settings: DVR tab, blackbox = 1, blackbox_baud 1500000, blackbox_osd 1; file list showing a .mp4 with its .bbl -->

### 飞行中会发生什么

- **每次解锁开一个新录像文件**：一次飞行 = 一个 `.mp4` + 一个 `.bbl` + 一个 `.sync`（日志在录像里的时间偏移，给 Gyroflow 用）。
- `dvr_trigger = arm`（第 5 篇）时只在解锁期间录，再多录 `dvr_arm_tail` 秒。
- 日志每 2 秒写一次卡，突然断电最多丢 2 秒左右。
- 没在录像（没插卡、录像关了）就**不存 `.bbl`**，但 OSD 那部分照样工作。

`fpv blackbox status` 在解锁时显示 `logging`。上锁后 DVR 页里会出现和录像同名的 `.bbl`，可以用 Blackbox Explorer 打开看看。

### 用黑匣子给 OSD 提供遥测

`blackbox_osd = 1` 时，板子边收日志边解码，每秒 5 次把电压、电流、mAh、RSSI 和飞行模式发给 OSD。不用多接线，**也不用插卡**：Mini B 不插 TF 卡，OSD 一样有数据。

这个我在自己的飞控上实际飞过：OSD 上显示 7.2V、LQ 和 STABILIZE / ARMED。

有两点要知道：

- 数据**只在解锁时有**（`blackbox_mode = NORMAL`），上锁后 OSD 显示 **NO FC DATA**。
- mAh 是板子按电流累计出来的，每次解锁从 0 开始。

如果 UART3 上的 MAVLink 也在给 OSD 供数据，设 `blackbox_osd 0`，免得两边打架。

### Gyroflow

把 `.mp4` 和同名的 `.bbl` 拖进 [Gyroflow](https://gyroflow.xyz/)，用 `.sync` 文件里的 `offset_ms` 当初始偏移，再让 Gyroflow 自动同步细调。Gyroflow 还需要这颗镜头的标定文件。

## 检查清单

- [ ] 10 / 12 / 13 号脚和 GND 的接线已对照引脚图
- [ ] MAVLink：飞控 UART 115200，OSD 上有飞控数据
- [ ] `remote_enabled` 保持关闭（或只在用自己的密钥时打开）
- [ ] 黑匣子：自测通过，Betaflight 设为 Serial + `NORMAL` 并记录 Battery / RSSI，`blackbox 1`，`dvr 1`
- [ ] 测试解锁一次：录像旁边出现 `.bbl`

**下一篇：** [第 8 篇：WiFi 热点模式](tutorial-08-wifi-hotspot.zh.md)
