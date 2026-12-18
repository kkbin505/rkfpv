---
title: "rkfpv 教程 5：录像设置"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 5
---

# rkfpv 教程 5：录像设置

天空端可以把视频录到自己的 TF 卡上：画质完整，没有无线丢包的花屏。回看炸机、分享飞行、以后用 Gyroflow 增稳（第 7 篇）都用得上。这一篇讲 **DVR（录像）** 页：准备卡、录像设置，以及怎么把文件拿到电脑上。

**需要准备**

- 板子里插着 TF 卡，**先插卡再上电**（Mini A：就是系统卡；Mini B：一张没有系统的卡，见第 1 篇）
- 通过 USB 线连上配置工具（第 2 篇）

**这一篇讲**

- 格式化卡，以及为什么用 ext4
- 打开录像，以及只在解锁时录
- 文件长度、保留空间、覆盖旧文件
- 下载和删除录像

![DVR 页](/img/tutorial/05-dvr-tab.png)
<!-- SHOT 05-dvr-tab: DVR tab over USB: recording state, "x GB free of y GB", file list with a few rec_ files, settings below -->

## 卡

卡别太差。我一开始用的是一张不知名的 4 GB 老卡，录像一写就出问题（I/O 报错，内核等卡超时），后来换了一张 **A1 的 16 GB** 卡，就再没出过事。

- **Mini A：** 不用管，第一次开机已经把系统卡剩下的空间变成了录像分区。
- **Mini B / Pro：** 新卡要格式化一次。在 DVR 页点 **Format card（格式化卡）**，或者：

  ```sh
  fpv dvr format --yes
  ```

  **会清空整张卡。** 格式化只能通过 USB 线做，热点上不行。

DVR 页显示 **card not ext4**，说明这张卡还没格式化成录像卡。

### 为什么用 ext4，不用 exFAT？

ext4 有**日志**：录到一半拔电池或者炸机，文件系统也不会乱。exFAT 没有日志，断电时机不对可能把卡上的文件系统弄坏，丢的就不只是最后一个文件了。代价是 Windows 打不开 ext4，所以录像要通过配置工具下载（见下文），不用读卡器。

录像文件是**分段 MP4（fragmented MP4）**：断电最多丢最后一两秒，其余部分照样能播。

## 打开录像

录像**默认关闭**（占内存，Mini 只有 64 MB）。把 `dvr` 设成 1，保存。下次进 FPV 板子就自动录。

```sh
fpv set dvr 1
```

| 设置 | 默认值 | 作用 |
|---|---|---|
| `dvr` | 0 | 录像开关。开 = FPV 启动就录。 |
| `dvr_trigger` | always | **always** = FPV 启动就录；**arm** = 只从解锁录到上锁后 `dvr_arm_tail` 秒 |
| `dvr_arm_tail` | 5 秒 | 用 `arm` 时，上锁后继续录的秒数（降落、炸机） |
| `dvr_usb` | 0 | 调试模式下（桌上）也录（关：桌上不录，除非手动点 Start） |
| `dvr_segment` | 600 秒 | 每个文件的长度，下一个文件从下一个关键帧开始 |
| `dvr_min_free` | 300 MB | 卡上保留的空间 |
| `dvr_overwrite` | 1 | 卡满时：1 = 删最旧的录像；0 = 停止录像 |
| `dvr_format` | mp4 | mp4（分段，断电后能播）或 ts |

### 只在解锁时录

`dvr_trigger = arm` 省得在录像里翻几分钟飞机趴在地上的画面。解锁信号来自飞控：Betaflight **黑匣子**或者 **MAVLink** 遥测（第 7 篇）。两样都没接，就用 `always`。

```sh
fpv set dvr_trigger arm dvr_arm_tail 5
```

解锁之前的画面是没有的：Mini 内存不够做预录。另外新文件会在解锁后稍晚一点才打开，我的日志里是 0.1–0.5 秒，所以起飞的头一下可能录不到。

![录像设置](/img/tutorial/05-dvr-settings.png)
<!-- SHOT 05-dvr-settings: DVR tab settings section: dvr = 1, dvr_trigger = arm, dvr_arm_tail 5, dvr_segment, dvr_min_free, dvr_overwrite -->

## 录什么：dvr_size

| `dvr_size` | 意思 |
|---|---|
| **link**（默认） | 录**图传那一路码流本身**：分辨率、码率、OSD 都和眼镜里一样，不额外占内存。 |
| 1920x1080、1280x720、2304x1296 | 用**第二个编码器**单独录一路更高画质的视频，会多占一些内存。 |

`link` 最稳，任何 `video_mode` 都能用。用 `link` 时录像里一定带 OSD，因为图传码流本来就带。

单独录一路，文件会好看很多。我飞的时候是图传 720p30，录像 1920x1080、10000 kbit/s VBR，`dvr_osd = 0`（不带 OSD，干净的画面方便 Gyroflow）：

```sh
fpv set dvr_size 1920x1080 dvr_bitrate 10000 dvr_rc vbr dvr_osd 0
```

照着做之前先知道这几点：

- **648p60** 不行：传感器做不到 60 fps 和 1080p 录像同时开。
- RV1103（Mini）带得动：1080p、10 Mbit/s 我 2026-12-17 实测过。
- RV1106（Pico Pro / Max）余量大得多，录像最高跑到过 35 Mbit/s。不过目前设置里最高只能填 20000 kbit/s。
- 我试过 15000 kbit/s，3–5 分钟后地面就没画面了，原因还没找到，所以我一直用 10000。

`dvr_bitrate`、`dvr_rc`、`dvr_gop` 和 `dvr_osd` 只在用第二个编码器时才有效。

## 开始、停止和状态

FPV 模式下 DVR 页显示录像状态：

- **● REC**：正在录，显示已写入多少 MB
- **waiting for keyframe**：从下一个关键帧开始录，一般一秒以内
- **card full** / **error**：检查卡

`dvr` 打开时，**Start recording / Stop recording（开始 / 停止录像）** 可以用。调试模式下（桌上）FPV 没在跑，这两个按钮是灰的，但下载和删除文件照样可以。

状态里出现 **frames dropped (card too slow?)**，就换一张更快的卡（A1 / U3）。

## 下载和删除

文件列表里是每个录像和大小。文件名是 `rec_SSSS_NN.mp4`：**SSSS** 是第几次开机，**NN** 是这次开机的第几个文件。用了黑匣子的话，日志和录像放一起，叫 `rec_SSSS_NN.bbl`（第 7 篇）。

- **USB 线：** **Download（下载）** 会问存到哪，然后通过 USB 复制。**Download all（全部下载）** 一次全拿。
- **热点（第 8 篇）：** Download 用手机浏览器保存，**Play（播放）** 在新标签页打开。还有一个只放录像的轻量页面：`http://10.0.0.1/recordings`。
- **Delete / Delete all（删除 / 全部删除）** 删除卡上的文件。

正在录的那个文件不能下载，也不能删。

![文件列表和下载按钮](/img/tutorial/05-dvr-files.png)
<!-- SHOT 05-dvr-files: DVR tab file list, a recording and its .bbl, Download / Play / Delete buttons highlighted -->

命令行：

```sh
fpv dvr status
fpv dvr list
fpv dvr start        # / stop
```

## 检查清单

- [ ] 先插卡再上电；已格式化（Mini B / Pro）
- [ ] `dvr = 1`；接了飞控用 `dvr_trigger` = `arm`，没接用 `always`
- [ ] `dvr_size`：用 `link`，或者单独录一路 1080p（10000 kbit/s）
- [ ] 下载了一段测试录像，电脑上能播

**下一篇：** [第 6 篇：OSD](tutorial-06-osd.zh.md)
