---
title: "rkfpv 教程 1：如何把Luckfox Pico Mini A / B 刷成一个高清天空端 rkfpv"
date: 2026-12-15
lang: zh
series: "rkfpv tutorial"
part: 1
---

# rkfpv 教程 1：给 Luckfox Pico Mini A / B 刷入 rkfpv

## 什么是 rkfpv

rkfpv是一个基于Luckfox RV1103 Pico Mini的一个天空端，因为这个开发板便宜、小巧，还带摄像头、USB-C和TF卡插槽，很适合用来做成天空端。于是有了这个项目。这是续SimpleTX后又一个非常好玩的项目。

这是 rkfpv 数字图传天空端系列教程的第一篇。把一个RV1103 Pico Mini刷成天空端。
另外还需要一块支持的网卡，目前测试过的是这两种：

- RTL8812AU
- RTL8812CU（5 GHz 热点暂时起不来，要用热点请选 AU）

**需要准备**
先去Luckfox下单一个pico mini + 配套的SC3336摄像头。这玩意价格是浮动的，我买的时候56，现在45。

- 一块 Luckfox Pico Mini **A** 或 **B**（RV1103）
- 一根 USB-Type-C **数据线**
- 一台电脑（Windows 或 Linux）
- Mini A：一张 TF 卡，如果要录制DVR建议 A1 等级
- Mini B：只作为天空端可以直接把固件刷到Flash里，但如果要录像，还需要准备一张A1以上的 TF 卡。

**这一篇讲**

- Mini A 和 Mini B 的区别，各用哪个镜像
- 怎么写 TF 卡镜像（Mini A）
- 怎么刷板载 NAND（Mini B，步骤参考 Luckfox 官方教程）
- 怎么确认第一次开机成功

> **Alpha 版本。** rkfpv 还在 alpha 阶段。每个新镜像刷完后都先在桌上测过再飞，不要在丢图会危及人员或财产的地方飞。

## Mini A 还是 Mini B？

两块板子长得几乎一样，用的是同一颗 RV1103，64 MB 内存（RAM）都集成在芯片里。区别在板子上有没有一颗闪存芯片：

| 板子 | 系统在 | 录像在 | 镜像文件 |
|---|---|---|---|
| **Pico Mini A** | TF 卡 | 同一张卡上的第二个分区 | `rkfpv-<版本>-mini-a-sd_update.img` |
| **Pico Mini B** | 板载 128 MB SPI NAND | 卡槽里的 TF 卡（可选） | `rkfpv-<版本>-mini-b` 文件夹（分区散文件） |

不确定手上是哪一块，就看 RV1103 旁边有没有一颗 NAND 芯片：Mini B 有，Mini A 没有。也可以看购买页面。当然最简单的是看价格：Mini B 多了一颗 NAND，比 Mini A 贵一些，其实差价够买一张16GB TF卡了。

![Pico Mini A：没有 NAND 芯片](01-mini-a.png)

![Pico Mini B：摄像头接口下面多了一颗 NAND 芯片](01-mini-b.png)

*图片来源：Luckfox 商品页。*

## 下载镜像

在 [Releases 页面](https://github.com/kkbin505/rkfpv/releases) 下载你那块板子的镜像，以及 `SHA256SUMS-images`。

刷之前先校验镜像：算出来的值要和 `SHA256SUMS-images` 里对应那一行一致。

```sh
sha256sum rkfpv-<版本>-mini-a-sd_update.img                  # Linux（macOS 用 shasum -a 256）
certutil -hashfile rkfpv-<版本>-mini-a-sd_update.img SHA256   # Windows
```

## Pico Mini B：刷板载 NAND

Mini B 有自己的闪存芯片，要在 **maskrom 模式**下通过 USB 写入镜像。驱动安装和 SocToolKit 的详细用法请参考 [Luckfox 官方刷写教程](https://wiki.luckfox.com/Luckfox-Pico-Plus-Mini/Flash-image)，这里只说和 rkfpv 有关的几点：

- **按住 Mini B 上的 BOOT 键**，再用 USB-C 线插到电脑上，插好以后松开 BOOT，板子就进了 maskrom 模式。
- 在 SocToolKit 里选芯片 **RV1103**，到「固件下载」页。
- 载入 **`rkfpv-<版本>-mini-b`** 文件夹，和官方固件的刷法一样，一个分区一个文件：download.bin、env、idblock、uboot、boot、userdata、rootfs。整包的 `update.img` 这个界面认不出来，我试过。
- **第一次刷（板子上还是原厂固件）：7 行全部勾上。** rkfpv 的分区表和原厂不一样，env、idblock、uboot、userdata 都要写，只勾 boot 和 rootfs 是起不来的。
- **板子上已经是 rkfpv，只是升级：** 勾 DownloadBin、boot、rootfs 就够了。userdata 不勾，你的设置会保留，就是下图这样。
- 刷完拔掉板子，再正常插上（不按 BOOT）。

![SocToolKit 固件下载页：rkfpv Mini B 的分区文件，升级时只勾 DownloadBin、boot、rootfs](01-soctoolkit-minib.png)

### Mini B 上的 TF 卡

Mini B 的 NAND 里放系统（rootfs 106 MB）和你的设置（userdata 16 MB），录像存到 TF 卡上。有两点要注意：

- **用一张没有系统的卡。** 可启动的卡优先级更高：卡上有系统的话（比如写过 Mini A 镜像或 Luckfox 官方镜像），Mini B 会从卡启动，不用你刷进 NAND 的系统。我在这里踩过坑。
- **先插卡再上电。** 开机以后再插的卡可能识别不到，稳妥起见先插卡再上电。

新卡要先格式化一次才能录像，第 5 篇（录像）会讲：配置工具里一个按钮，或者 `fpv dvr format --yes`。卡会格式化成 **ext4**，不是 FAT 或 exFAT。ext4 有日志，飞行中突然断电也不会把卡弄坏。缺点是 Windows 不能直接打开，所以录像要通过内置工具下载，不用读卡器。

## Pico Mini A：写 TF 卡

Mini A 从 TF 卡启动，整个系统都在卡上。**写镜像会清空整张卡。**

**Linux / macOS：** 用 `dd`。设备名一定要核对两遍，写错盘会把那块盘毁掉。

```sh
lsblk                                   # 找到卡，例如 /dev/sdb
sudo dd if=rkfpv-<版本>-mini-a-sd_update.img of=/dev/sdX bs=4M conv=fsync status=progress
```

**Windows：** 用 Luckfox 的 SocToolKit 写卡：切到 SD 卡烧录，选 `.img`，选卡，写入。

![SocToolKit 写 Mini A 的 TF 卡](img/01-soctoolkit-sd.png)
<!-- SHOT 01-soctoolkit-sd: SocToolKit in SD card mode, rkfpv-<version>-mini-a-sd_update.img and the TF card selected, just before writing -->

把卡插进 Mini A，上电。**第一次开机时，卡上剩下的空间会变成录像分区**，需要一点时间，耐心等一下。

## 确认第一次开机

**先不接 WiFi 网卡**，用 USB 线把板子插到电脑上。板子开机后最多等 10 秒找电脑，找到后进入**调试模式（debug）**：不开无线，只是 USB 线上的一个小网络设备。

用 Chrome 或 Edge 打开 **http://10.0.0.1/**。**Status（状态）** 页上显示固件版本，就说明刷机成功了。

![Status 页：Debug 模式，BOARD 卡片里显示固件版本](01-status.png)

装了 `adb` 的话也可以在终端里查：

```sh
adb shell fpv version
```

输出类似这样（版本号以你下载的镜像为准）：

```
rkfpv <版本> (mini), built <日期>
rkfpv commit: <commit>
luckfox-pico SDK: <commit>
```

配置工具下一篇详细讲。

**如果什么都没出现：**

- 换一根线。确保 USB-C 线是数据线。
- Mini B：把 TF 卡拔掉再试，可能是卡上的系统抢先启动了。
- Mini A：重新写卡，先校验镜像的 SHA256。
- Linux 不用装驱动；Windows 11 用系统自带的 RNDIS 驱动，已实测可用（Windows 10 预计一样，还没测过）；macOS 没有 RNDIS 驱动，改用热点（第 8 篇）。

## 检查清单

- [ ] 镜像已用 `SHA256SUMS-images` 校验
- [ ] Mini A：卡已写好，并且启动过一次（第一次开机建录像分区）
- [ ] Mini B：在 maskrom 模式下刷好 NAND；录像卡上**没有**系统
- [ ] http://10.0.0.1/（或 `adb shell fpv version`）能看到 rkfpv 版本

**下一篇：** [第 2 篇：天空端连接配置工具](tutorial-02-connect-configurator.zh.md)
