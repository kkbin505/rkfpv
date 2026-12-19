---
title: "rkfpv Tutorial 1: Turning a Luckfox Pico Mini A / B into an HD Air Unit"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 1
---

# rkfpv Tutorial 1: Flashing rkfpv to a Luckfox Pico Mini A or B

## What is rkfpv

rkfpv is an air unit built on the Luckfox RV1103 Pico Mini. The board is cheap and tiny, and it comes with a camera, USB-C and a TF card slot, which makes it a good fit for an air unit. So this project happened. After SimpleTX, it's another really fun one.

This is the first part of the rkfpv digital FPV air unit series: turning an RV1103 Pico Mini into an air unit.
You also need a supported WiFi card. These two have been tested:

- RTL8812AU
- RTL8812CU (its 5 GHz hotspot doesn't come up yet; pick the AU if you want the hotspot)

**You will need**

First, order a Pico Mini plus the matching SC3336 camera from Luckfox. The price moves around: I paid 56 CNY, now it's 45.

- a Luckfox Pico Mini **A** or **B** (RV1103)
- a USB Type-C **data cable**
- a PC (Windows or Linux)
- Mini A: a TF card; A1 class if you want DVR recording
- Mini B: as a pure air unit you can flash the firmware straight to the onboard flash, but for recordings you also need an A1 (or better) TF card

**You will learn**

- the difference between the Mini A and Mini B, and which image to use
- how to write the TF card image (Mini A)
- how to flash the onboard NAND (Mini B, following Luckfox's own guide)
- how to check that the first boot worked

> **Alpha software.** rkfpv is in alpha. Bench-test every new image after flashing, before you fly it, and don't fly where losing the picture would put people or property at risk.

## Mini A or Mini B?

The two boards look almost the same. Both use the same RV1103 chip, with 64 MB of RAM built into the chip. The difference is whether there is a flash chip on the board:

| Board | System on | Recordings on | Image file |
|---|---|---|---|
| **Pico Mini A** | the TF card | a second partition on the same card | `rkfpv-<version>-mini-a-sd_update.img` |
| **Pico Mini B** | onboard 128 MB SPI NAND | a TF card in the slot (optional) | `rkfpv-<version>-mini-b` folder (partition files) |

If you're not sure which one you have, look for the NAND chip next to the RV1103: the Mini B has one, the Mini A doesn't. Or check the shop listing. The easiest way is the price: the Mini B has an extra NAND chip and costs a bit more. Honestly, the difference would buy you a 16 GB TF card.

![Pico Mini A: no NAND chip](01-mini-a.png)

![Pico Mini B: an extra NAND chip below the camera connector](01-mini-b.png)

*Pictures: Luckfox product page.*

## Download the image

Download the image for your board from the [Releases page](https://github.com/kkbin505/rkfpv/releases), together with `SHA256SUMS-images`.

Check the image before flashing: the value you get must match the line for that file in `SHA256SUMS-images`.

```sh
sha256sum rkfpv-<version>-mini-a-sd_update.img                  # Linux (macOS: shasum -a 256)
certutil -hashfile rkfpv-<version>-mini-a-sd_update.img SHA256   # Windows
```

## Pico Mini B: flash the onboard NAND

The Mini B has its own flash chip, so you write the image over USB in **maskrom mode**. For the driver install and how to use SocToolKit, follow [Luckfox's official flashing guide](https://wiki.luckfox.com/Luckfox-Pico-Plus-Mini/Flash-image). Here are only the rkfpv-specific bits:

- **Hold the BOOT button** on the Mini B, then plug it into the PC with the USB-C cable. Release BOOT once it's in; the board is now in maskrom mode.
- In SocToolKit choose the chip **RV1103** and go to the firmware download page.
- Load the **`rkfpv-<version>-mini-b`** folder, the same way as the official firmware: one file per partition (download.bin, env, idblock, uboot, boot, userdata, rootfs). This page doesn't recognise the single packed `update.img`; I tried.
- **First flash (the board still has the stock firmware): tick all 7 rows.** rkfpv's partition table is different from stock, so env, idblock, uboot and userdata must be written too. With only boot and rootfs ticked, it won't boot.
- **The board already runs rkfpv and you're upgrading:** DownloadBin, boot and rootfs are enough. Leave userdata unticked and your settings stay, as in the picture below.
- When it's done, unplug the board and plug it in again normally (without BOOT).

![SocToolKit firmware download page: rkfpv Mini B partition files, upgrade with only DownloadBin, boot and rootfs ticked](01-soctoolkit-minib.png)

### The TF card on the Mini B

On the Mini B the NAND holds the system (rootfs 106 MB) and your settings (userdata 16 MB). Recordings go to the TF card. Two things to know:

- **Use a card with no system on it.** A bootable card wins: if the card has a system on it (for example the Mini A image, or a Luckfox image), the Mini B boots from the card and ignores what you flashed to the NAND. I fell into this one myself.
- **Insert the card before power-on.** A card inserted after boot may not be seen, so to be safe put it in first.

A new card has to be formatted once before it can record. Part 5 (DVR) covers it: one button in the configurator, or `fpv dvr format --yes`. The card is formatted as **ext4**, not FAT or exFAT. ext4 has a journal, so a power cut in flight won't damage the card. The downside is that Windows can't open it directly, so you download recordings with the built-in tool instead of a card reader.

## Pico Mini A: write the TF card

The Mini A boots from the TF card, so the whole system lives on the card. **Writing the image erases the whole card.**

**Linux / macOS:** use `dd`. Check the device name twice; writing to the wrong disk destroys it.

```sh
lsblk                                   # find the card, e.g. /dev/sdb
sudo dd if=rkfpv-<version>-mini-a-sd_update.img of=/dev/sdX bs=4M conv=fsync status=progress
```

**Windows:** write the card with Luckfox's SocToolKit: switch to SD card mode, pick the `.img`, pick the card, write.

![SocToolKit writing the Mini A TF card](/img/tutorial/01-soctoolkit-sd.png)
<!-- SHOT 01-soctoolkit-sd: SocToolKit in SD card mode, rkfpv-<version>-mini-a-sd_update.img and the TF card selected, just before writing -->

Put the card in the Mini A and power it up. **On the first boot the rest of the card becomes the recordings partition.** That takes a moment, so be patient.

## Check the first boot

**Leave the WiFi card unplugged** and connect the board to your PC with the USB cable. The board waits up to 10 seconds for a PC, finds one, and starts in **debug mode**: no radio, just a small network device on the USB cable.

Open **http://10.0.0.1/** in Chrome or Edge. If the **Status** tab shows a firmware version, flashing worked.

![Status tab: Debug mode, firmware version in the BOARD card](01-status.png)

If you have `adb` installed, you can also check from a terminal:

```sh
adb shell fpv version
```

The output looks like this (the version is whatever image you downloaded):

```
rkfpv <version> (mini), built <date>
rkfpv commit: <commit>
luckfox-pico SDK: <commit>
```

The configurator gets its own part next.

**If nothing appears:**

- Try another cable. Make sure the USB-C cable is a data cable.
- Mini B: take the TF card out and try again; a system on the card may be booting first.
- Mini A: rewrite the card, and check the SHA256 of the image first.
- Linux needs no driver. Windows 11 uses its built-in RNDIS driver, tested and working (Windows 10 should be the same, not tested yet). macOS has no RNDIS driver: use the hotspot instead (part 8).

## Checklist

- [ ] Image checked against `SHA256SUMS-images`
- [ ] Mini A: card written and booted once (the first boot creates the recordings partition)
- [ ] Mini B: NAND flashed in maskrom mode; the recordings card has **no** system on it
- [ ] http://10.0.0.1/ (or `adb shell fpv version`) shows the rkfpv version

**Next:** [Part 2: Connecting the air unit to the configurator](tutorial-02-connect-configurator.md)
