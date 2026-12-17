---
title: "rkfpv 教程 1：给 Luckfox Pico Mini A / B 刷入 rkfpv"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 1
---

# rkfpv 教程 1：给 Luckfox Pico Mini A / B 刷入 rkfpv

这是 rkfpv 数字图传天空端系列教程的第一篇。这一篇把固件刷进板子。看完以后，你的 Pico Mini 能启动 rkfpv，并且能查到固件版本。

**需要准备**

- 一块 Luckfox Pico Mini **A** 或 **B**（RV1103）
- 一根 USB-C **数据线**（不能是只能充电的线）
- 一台电脑（Windows 或 Linux）
- Mini A：一张 TF 卡，8 GB 以上，建议 A1 等级
- Mini B：可选，一张用来录像的 TF 卡

**这一篇讲**

- Mini A 和 Mini B 的区别，各用哪个镜像
- 怎么写 TF 卡镜像（Mini A）
- 怎么用 SocToolKit 或 `upgrade_tool` 刷板载 NAND（Mini B）
- 怎么确认第一次开机成功

> **Alpha 版本。** rkfpv 还在 alpha 阶段。每个新镜像都先在桌上测过再飞，不要在丢图会危及人员或财产的地方飞。

## Mini A 还是 Mini B？

两块板子长得几乎一样，区别在系统放在哪里：

| 板子 | 系统在 | 录像在 | 镜像文件 |
|---|---|---|---|
| **Pico Mini A** | TF 卡 | 同一张卡上的第二个分区 | `rkfpv-<版本>-mini-a-sd_update.img` |
| **Pico Mini B** | 板载 128 MB SPI NAND | 卡槽里的 TF 卡（可选） | `rkfpv-<版本>-mini-b-update.img` |

不确定手上是哪一块，就看 RV1103 旁边有没有一颗 NAND 芯片：Mini B 有，Mini A 没有。也可以看购买页面。

![Pico Mini A 和 Mini B 并排](/img/tutorial/01-mini-a-vs-b.jpg)
<!-- SHOT 01-mini-a-vs-b: photo, Mini A and Mini B side by side, top side up, arrow on the SPI NAND chip of the Mini B -->

## 下载镜像

在 [Releases 页面](https://github.com/kkbin505/rkfpv/releases) 下载你那块板子的镜像。每个版本都带一个 `SHA256SUMS-images` 文件，刷之前先校验：

```sh
sha256sum -c SHA256SUMS-images --ignore-missing      # Linux / macOS
```

Windows 上用 PowerShell：`Get-FileHash .\rkfpv-<版本>-mini-b-update.img`，把结果和 `SHA256SUMS-images` 里对应的那一行比较。

![Release 页面上的镜像文件](/img/tutorial/01-release-page.png)
<!-- SHOT 01-release-page: GitHub release page, assets list expanded, highlight the mini-a and mini-b images and SHA256SUMS-images -->

## Pico Mini A：写 TF 卡

Mini A 从 TF 卡启动，整个系统都在卡上。**写镜像会清空整张卡。**

**Linux / macOS：** 用 `dd`。设备名一定要核对两遍，写错盘会把那块盘毁掉。

```sh
lsblk                                   # 找到卡，例如 /dev/sdb
sudo dd if=rkfpv-<版本>-mini-a-sd_update.img of=/dev/sdX bs=4M conv=fsync status=progress
```

**Windows：** 用 **balenaEtcher** 或 **Rufus** 这类按原样写镜像的工具，它们和 `dd` 一样逐字节复制。选 `.img`，选卡，写入。*在 Windows 上还没用 rkfpv 镜像测过，用哪个成功了请告诉我。*

![balenaEtcher 选好了 Mini A 镜像](/img/tutorial/01-etcher.png)
<!-- SHOT 01-etcher: balenaEtcher (or Rufus) with rkfpv-<version>-mini-a-sd_update.img and the TF card selected, just before Flash -->

把卡插进 Mini A，上电。**第一次开机时，卡上剩下的空间会变成录像分区**，需要一点时间，耐心等一下。

## Pico Mini B：刷板载 NAND

Mini B 有自己的闪存芯片，要在 **maskrom 模式**下通过 USB 写入镜像。

### Windows：SocToolKit

1. 安装 Rockchip 的 USB 驱动（**DriverAssistant**）和 Luckfox 的 **SocToolKit**，都在 Luckfox 的下载页面。
2. **按住 Mini B 上的 BOOT 键**，再用 USB-C 线插到电脑上，插好以后松开 BOOT。这时板子在 maskrom 模式，SocToolKit 里能看到设备。
3. 在 SocToolKit 里选芯片 **RV1103**。
4. 载入 `rkfpv-<版本>-mini-b-update.img`，点 **Download（下载）**，等它完成。
5. 拔掉板子，再正常插上（不按 BOOT）。

![SocToolKit 选好 RV1103](/img/tutorial/01-soctoolkit.png)
<!-- SHOT 01-soctoolkit: SocToolKit main window, chip RV1103 selected, device found in maskrom, image loaded, Download button highlighted -->

![按住 BOOT 键](/img/tutorial/01-boot-button.jpg)
<!-- SHOT 01-boot-button: close-up photo of a finger on the BOOT button of the Mini B while plugging in the cable -->

### Linux：upgrade_tool

Luckfox 的 `upgrade_tool` 在命令行里做同样的事。按第 2 步进入 maskrom 模式，然后：

```sh
sudo upgrade_tool uf rkfpv-<版本>-mini-b-update.img
```

Linux 能直接用命令行刷，是因为 `upgrade_tool` 直接通过 USB 和板子通信；Windows 上常用的是图形界面的 SocToolKit。

### Mini B 上的 TF 卡

Mini B 的 NAND 里放系统（rootfs 106 MB）和你的设置（userdata 16 MB），录像存到 TF 卡上。有两点要注意：

- **用一张没有系统的卡。** 可启动的卡优先级更高：卡上有系统的话（比如写过 Mini A 镜像或 Luckfox 官方镜像），Mini B 会从卡启动，不用你刷进 NAND 的系统。很多人在这里踩坑。
- **上电前插卡。** 上电后才插的卡识别不到（Pro 上已确认，Mini B 预计一样）。

新卡要先格式化一次才能录像，第 5 篇（录像）会讲：配置工具里一个按钮，或者 `fpv dvr format --yes`。卡会格式化成 **ext4**，不是 FAT 或 exFAT。ext4 有日志，飞行中突然断电也不会把卡弄坏。缺点是 Windows 不能直接打开，所以录像要通过配置工具下载，不用读卡器。

## 确认第一次开机

**先不接 WiFi 网卡**，用 USB 线把板子插到电脑上。板子开机后最多等 10 秒找电脑，找到后进入**调试模式（debug）**：不开无线，只是 USB 线上的一个小网络设备。

用 Chrome 或 Edge 打开 **http://10.0.0.1/**。**Status（状态）** 页上显示固件版本，就说明刷机成功了。

![Status 页显示固件版本](/img/tutorial/01-status-version.png)
<!-- SHOT 01-status-version: configurator Status tab over USB, highlight the "firmware <version>" line and the Debug mode badge -->

装了 `adb` 的话也可以在终端里查：

```sh
adb shell fpv version
```

配置工具下一篇详细讲。

**如果什么都没出现：**

- 换一根线。很多 USB-C 线只能充电。
- Mini B：把 TF 卡拔掉再试，可能是卡上的系统抢先启动了。
- Mini A：重新写卡，先校验镜像的 SHA256。
- Linux 不用装驱动；Windows 10/11 应该用自带的 RNDIS 驱动（*预计可以，还没测过*）；macOS 没有 RNDIS 驱动，改用热点（第 8 篇）。

## 检查清单

- [ ] 镜像已用 `SHA256SUMS-images` 校验
- [ ] Mini A：卡已写好，并且启动过一次（第一次开机建录像分区）
- [ ] Mini B：在 maskrom 模式下刷好 NAND；录像卡上**没有**系统
- [ ] http://10.0.0.1/（或 `adb shell fpv version`）能看到 rkfpv 版本

**下一篇：** [第 2 篇：天空端连接配置工具](tutorial-02-connect-configurator.zh.md)
