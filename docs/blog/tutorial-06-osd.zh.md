---
title: "rkfpv 教程 6：OSD"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 6
---

# rkfpv 教程 6：OSD

rkfpv 的 OSD（飞行模式、电池、计时、链路质量……）是**在天空端直接画进视频里的**。所以任何能显示视频的地面站都能看到 OSD：PixelPilot、Radxa 或 CoreELEC 棒、电脑，地面不用做任何设置。这一篇讲怎么摆放元素、数据从哪里来，以及 OSD 怎么进到录像里。

**需要准备**

- 配置工具（第 2 篇），打开 **▶ Preview（预览）** 最方便
- 电池和飞行模式数据：通过 MAVLink 或黑匣子接好的飞控（第 7 篇）

**这一篇讲**

- 打开和关闭 OSD
- 在 OSD 页摆放元素
- 每个元素显示什么、数据从哪里来
- 录像里的 OSD

> OSD 在 alpha 版本里是**实验性**功能。默认打开（`osd = 1`），我飞的时候工作正常，但难免有不完善的地方。

## OSD 页

**OSD** 页的用法和 Betaflight 一样：

- **左边：** 元素列表。**勾选才显示**，取消勾选就隐藏。
- **右边：** 画面。**拖动**元素换位置，会吸附到字符网格上。
- **背景：** 开着预览时，背景就是**实时摄像头画面**，上面的 OSD 是板子自己画的。虚线框是拖动用的把手，松手约一秒后真正的 OSD 就跟过去。没开预览时，背景是一张天空和地面的壁纸，元素显示示例数值。

![OSD 页，背景是实时画面](/img/tutorial/06-osd-tab.png)
<!-- SHOT 06-osd-tab: desktop, OSD tab with Preview running: element list on the left (all ticked), live picture with dashed handles on the right -->

**每次勾选和拖动都会立刻写进板子**，这一页没有 Save 按钮。FPV 或预览在运行时马上生效，不用重启视频。

**Default layout（默认布局）** 把所有元素恢复到默认位置，并全部打开。

### 对齐

每个元素是一个框，宽度按它最长的文字计算。框在画面**左三分之一**时文字左对齐，**中间三分之一**居中，**右三分之一**右对齐。所以放在右边缘的元素，文字变长了也还贴着右边。

位置按画面的千分比保存，换分辨率（720p、648p60、1080p 录像）时布局不变。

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

**飞控数据从哪里来：**

- **UART3 上的 MAVLink**：ArduPilot、PX4、INAV，或 Betaflight 的 MAVLink 遥测（第 7 篇）。
- **Betaflight 黑匣子**（`blackbox_osd = 1`，默认开）：适合没有空余串口接 MAVLink 的 Betaflight 飞机。板子本来就在录黑匣子日志，顺便解码，从里面取电池、电流、RSSI 和飞行模式（第 7 篇）。

两样都没有时，OSD 显示 **NO FC DATA**，只有板子自己的元素（REC、温度、分辨率、准星）有数值。

ArduPilot 和 PX4 只有在地面站请求时才发电池和遥控消息。`mav_request_hz`（Telemetry 页，默认 2）让板子去请求，飞控里不会保存任何东西。

## OSD 设置

| 设置 | 默认值 | 作用 |
|---|---|---|
| `osd` | 1 | 视频里画 OSD 的开关（restart） |
| `osd_layout` | （由 OSD 页设置） | 每个元素的位置和开关，格式 `名字:显示:x:y` |
| `osd_ext_port` | 0（关） | 板子上其他程序画框和文字用的 UDP 端口（例如目标检测，见 `docs/extending.md`） |

`osd = 0` 时，OSD 页顶部会提示，并有一个打开它的按钮。

## 录像里的 OSD

用 `dvr_size = link`（默认值，也是 Mini 上唯一实际可行的选择）时，录像**就是**图传码流，所以 OSD 和眼镜里一样。

想要不带 OSD 的干净录像（比如给 Gyroflow 用），设 `dvr_osd = 0`。这只在用单独的录像编码器（`dvr_size` 不是 `link`）时有效，而 Mini 的内存不够。在 Mini 上可以改成把不需要的元素关掉。

## 适合 FPV 的布局

我自己用的：电池放左下角，飞行模式和解锁状态放左上，计时和温度放右上，链路质量放右下，准星关掉。画面中间留空，飞的时候眼睛就看那里。

![地面站 / 眼镜里的 OSD](/img/tutorial/06-osd-ground.jpg)
<!-- SHOT 06-osd-ground: photo or screenshot of the ground station (PixelPilot / CoreELEC) showing the OSD in flight or on the bench with FC data -->

## 检查清单

- [ ] `osd = 1`
- [ ] 在 OSD 页摆好元素，画面中间留空
- [ ] 第 7 篇接好线后有飞控数据（不再显示 **NO FC DATA**）
- [ ] 在录像里检查过

**下一篇：** [第 7 篇：黑匣子和 MAVLink](tutorial-07-blackbox-mavlink.zh.md)
