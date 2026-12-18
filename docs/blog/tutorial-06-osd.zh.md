---
title: "rkfpv 教程 6：OSD"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 6
---

# rkfpv 教程 6：OSD

rkfpv 的 OSD（飞行模式、电池、计时、链路质量……）是**在天空端直接画进视频里的**。所以不管用什么地面站，PixelPilot、Radxa 或 CoreELEC 棒、电脑，只要能出图就有 OSD，地面上什么都不用设。

**需要准备**

- 配置工具（第 2 篇），打开 **▶ Preview（预览）** 最方便
- 要显示电池和飞行模式：用 MAVLink 或黑匣子接好的飞控（第 7 篇）

**这一篇讲**

- 打开和关闭 OSD
- 在 OSD 页摆放元素
- 每个元素的数据从哪里来
- 录像里的 OSD

> OSD 在 alpha 版本里还是**实验性**功能。默认打开（`osd = 1`），我飞的时候没问题，但难免有不完善的地方。

## OSD 页

用过 Betaflight 的 OSD 页，这里基本不用学：

- **左边：** 元素列表，勾上就显示，取消就隐藏。
- **右边：** 画面。**拖动**元素换位置，会吸附到字符网格上。
- **背景：** 开着预览时就是**实时画面**，上面是板子自己画的真 OSD。虚线框只是拖动用的把手，松手大概一秒后真 OSD 就跟过去了。没开预览时背景是一张天空和地面的壁纸，显示示例数值。

![OSD 页，背景是实时画面](/img/tutorial/06-osd-tab.png)
<!-- SHOT 06-osd-tab: desktop, OSD tab with Preview running: element list on the left (all ticked), live picture with dashed handles on the right -->

**每次勾选、每次拖动都会马上写进板子**，这一页没有 Save 按钮，也不用重启视频。

**Default layout（默认布局）** 把所有元素放回默认位置，并全部打开。

### 对齐

每个元素是一个框，宽度按它最长的文字算。框在画面**左三分之一**时文字左对齐，**中间三分之一**居中，**右三分之一**右对齐。所以贴着右边放的元素，文字变长了也还贴着右边。

位置按画面的千分比保存，换分辨率（720p、648p60、1080p 录像）布局不会跑。

![拖动元素](/img/tutorial/06-osd-drag.png)
<!-- SHOT 06-osd-drag: OSD tab, the battery element being dragged to a new position, snap grid visible -->

## 元素

| 元素 | 显示 | 数据来源 |
|---|---|---|
| Flight mode（飞行模式） | ACRO、STABILIZE、RTL… | 飞控 |
| Armed / disarmed（解锁状态） | ARMED / DISARMED | 飞控 |
| Recording（录像） | 录像时显示 REC | 板子 |
| Flight timer（飞行计时） | 解锁后的时间 | 飞控（解锁） |
| CPU temperature（CPU 温度） | RV1103 的温度 | 板子 |
| Battery V / A / %（电池） | 电压、电流、百分比 | 飞控 |
| Used capacity（已用容量） | 已用 mAh | 飞控（或板子按电流累计） |
| Resolution / fps（分辨率 / 帧率） | 例如 1152x648 60 | 板子 |
| Uplink RSSI / LQ（上行） | 地面到天空的无线链路，由天空端的 wfb 接收机测量 | wfb-ng |
| RC link quality（遥控链路质量） | 遥控接收机的链路质量 | 飞控 |
| Crosshair（准星） | 画面中心标记 | — |

**飞控数据有两个来源：**

- **UART3 上的 MAVLink**：ArduPilot、PX4、INAV，或 Betaflight 的 MAVLink 遥测（第 7 篇）。
- **Betaflight 黑匣子**（`blackbox = 1`，`blackbox_osd = 1` 默认就是开的）：给没有空余串口接 MAVLink 的 Betaflight 飞机用。我自己的飞机就是这样，所以我飞的就是这种。细节见第 7 篇。

两样都没有的话，OSD 显示 **NO FC DATA**，只有板子自己的元素（REC、温度、分辨率、准星）有数值。

ArduPilot 和 PX4 只有地面站请求时才发电池和遥控消息。`mav_request_hz`（Telemetry 页，默认 2）让板子替你去请求，飞控里不会保存任何东西。

## OSD 设置

| 设置 | 默认值 | 作用 |
|---|---|---|
| `osd` | 1 | 视频里画 OSD 的开关（restart） |
| `osd_layout` | （由 OSD 页设置） | 每个元素的位置和开关，格式 `名字:显示:x:y` |
| `osd_ext_port` | 0（关） | 板子上其他程序画框和文字用的 UDP 端口（例如目标检测，见 `docs/extending.md`） |

`osd = 0` 时，OSD 页顶部会提示，并给一个打开它的按钮。

## 录像里的 OSD

`dvr_size = link`（默认）时，录像**就是**图传码流，OSD 和眼镜里看到的一样。

想要不带 OSD 的干净录像（比如给 Gyroflow 用），设 `dvr_osd = 0`。前提是录像有自己的编码器，也就是 `dvr_size` 设成一个分辨率而不是 `link`。我的 Mini 上，图传 720p30 的同时录 1080p 是可以的；但 648p60 时传感器带不动再出一路 1080p，只能用 `link`。只能用 `link` 的话，就把不想进录像的元素关掉。

## 我的布局

电池放左下角，飞行模式和解锁状态放左上，计时和温度放右上，链路质量放右下，准星关掉。画面中间留空，飞的时候眼睛就盯着那里。

![地面站 / 眼镜里的 OSD](/img/tutorial/06-osd-ground.jpg)
<!-- SHOT 06-osd-ground: photo or screenshot of the ground station (PixelPilot / CoreELEC) showing the OSD in flight or on the bench with FC data -->

## 检查清单

- [ ] `osd = 1`
- [ ] 在 OSD 页摆好元素，画面中间留空
- [ ] 第 7 篇接好线后有飞控数据（不再显示 **NO FC DATA**）
- [ ] 在录像里检查过

**下一篇：** [第 7 篇：黑匣子和 MAVLink](tutorial-07-blackbox-mavlink.zh.md)
