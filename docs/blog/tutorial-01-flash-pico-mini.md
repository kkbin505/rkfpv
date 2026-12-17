---
title: "rkfpv Tutorial 1: Flashing rkfpv to a Luckfox Pico Mini A or B"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 1
---

# rkfpv Tutorial 1: Flashing rkfpv to a Luckfox Pico Mini A or B

This is the first part of a step-by-step series on building an rkfpv digital FPV air unit. In this part we put the firmware on the board. By the end, your Pico Mini boots rkfpv and you can check its version.

**You will need**

- a Luckfox Pico Mini **A** or **B** (RV1103)
- a USB-C data cable (not a charge-only cable)
- a PC (Windows or Linux)
- Mini A: a TF card, 8 GB or more (A1 class recommended)
- Mini B: optionally a TF card for recordings

**You will learn**

- the difference between the Mini A and Mini B, and which image to use
- how to write the TF card image (Mini A)
- how to flash the onboard NAND with SocToolKit or `upgrade_tool` (Mini B)
- how to check that the first boot worked

> **Alpha software.** rkfpv is in alpha. Bench-test every new image before you fly it, and don't fly where losing the picture would put people or property at risk.

## Mini A or Mini B?

The two boards look almost the same. The difference is where the system lives:

| Board | System on | Recordings on | Image file |
|---|---|---|---|
| **Pico Mini A** | the TF card | a second partition on the same card | `rkfpv-<version>-mini-a-sd_update.img` |
| **Pico Mini B** | onboard 128 MB SPI NAND | a TF card in the slot (optional) | `rkfpv-<version>-mini-b-update.img` |

If you're not sure which one you have, look for the NAND chip next to the RV1103: the Mini B has one, the Mini A doesn't. Or check the shop listing.

![Pico Mini A and Mini B side by side](/img/tutorial/01-mini-a-vs-b.jpg)
<!-- SHOT 01-mini-a-vs-b: photo, Mini A and Mini B side by side, top side up, arrow on the SPI NAND chip of the Mini B -->

## Download the image

Get the image for your board from the [Releases page](https://github.com/kkbin505/rkfpv/releases). Each release also has a `SHA256SUMS-images` file. Check your download against it before flashing:

```sh
sha256sum -c SHA256SUMS-images --ignore-missing      # Linux / macOS
```

On Windows, PowerShell does the same: `Get-FileHash .\rkfpv-<version>-mini-b-update.img`. Compare the result with the line in `SHA256SUMS-images`.

![Release page with the image files](/img/tutorial/01-release-page.png)
<!-- SHOT 01-release-page: GitHub release page, assets list expanded, highlight the mini-a and mini-b images and SHA256SUMS-images -->

## Pico Mini A: write the TF card

The Mini A boots from the TF card, so the whole system goes onto the card. **Writing the image erases the whole card.**

**Linux / macOS:** use `dd`. Check the device name twice; writing to the wrong disk destroys it.

```sh
lsblk                                   # find the card, e.g. /dev/sdb
sudo dd if=rkfpv-<version>-mini-a-sd_update.img of=/dev/sdX bs=4M conv=fsync status=progress
```

**Windows:** use a raw image writer such as **balenaEtcher** or **Rufus**. They copy the file byte for byte, like `dd`. Pick the `.img`, pick the card, and write. *Not yet tested with rkfpv images on Windows: tell me which tool worked for you.*

![balenaEtcher with the Mini A image selected](/img/tutorial/01-etcher.png)
<!-- SHOT 01-etcher: balenaEtcher (or Rufus) with rkfpv-<version>-mini-a-sd_update.img and the TF card selected, just before Flash -->

Put the card in the Mini A and power it up. **On the first boot the rest of the card becomes the recordings partition.** This takes a moment, so give it time.

## Pico Mini B: flash the onboard NAND

The Mini B has its own flash chip, so you write the image over USB in **maskrom mode**.

### Windows: SocToolKit

1. Install Rockchip's USB driver (**DriverAssistant**) and Luckfox's **SocToolKit**. Both are on Luckfox's download page.
2. **Hold the BOOT button** on the Mini B, then plug it into the PC with the USB-C cable. Release BOOT once it's plugged in. The board is now in maskrom mode, and SocToolKit shows a device.
3. In SocToolKit choose the chip **RV1103**.
4. Load `rkfpv-<version>-mini-b-update.img` and click **Download**. Wait for it to finish.
5. Unplug the board, then plug it in again normally (without BOOT).

![SocToolKit with RV1103 selected](/img/tutorial/01-soctoolkit.png)
<!-- SHOT 01-soctoolkit: SocToolKit main window, chip RV1103 selected, device found in maskrom, image loaded, Download button highlighted -->

![Holding the BOOT button](/img/tutorial/01-boot-button.jpg)
<!-- SHOT 01-boot-button: close-up photo of a finger on the BOOT button of the Mini B while plugging in the cable -->

### Linux: upgrade_tool

Luckfox's `upgrade_tool` does the same from the command line. Enter maskrom mode as in step 2, then:

```sh
sudo upgrade_tool uf rkfpv-<version>-mini-b-update.img
```

Linux can do this from the command line because `upgrade_tool` talks to the board directly over USB. On Windows, SocToolKit is the usual graphical front end.

### The TF card on the Mini B

On the Mini B the NAND holds the system (rootfs 106 MB) and your settings (userdata 16 MB). Recordings go to a TF card. Two things to know:

- **Use a card with no system on it.** A bootable card always wins: if the card has a system on it (for example the Mini A image, or a Luckfox image), the Mini B boots from the card and ignores your NAND install. This catches a lot of people.
- **Insert the card before power-on.** A card inserted later is not seen (confirmed on the Pro; the Mini B is expected to behave the same).

A new card has to be formatted once for recordings. We'll do that in part 5 (DVR): it's one button in the configurator, or `fpv dvr format --yes`. The card is formatted as **ext4**, not FAT or exFAT. ext4 has a journal, so a power cut in flight doesn't damage the card. The downside is that Windows can't open it directly, so you download recordings through the configurator instead.

## Check the first boot

Plug the board into your PC with the USB cable, **without the WiFi card connected**. The board waits up to 10 seconds for a PC, finds one, and starts in **debug mode**: no radio, just a small network device on the USB cable.

Open **http://10.0.0.1/** in Chrome or Edge. The **Status** tab shows the firmware version. If you see it, flashing worked.

![Status tab showing the firmware version](/img/tutorial/01-status-version.png)
<!-- SHOT 01-status-version: configurator Status tab over USB, highlight the "firmware <version>" line and the Debug mode badge -->

If you have `adb` installed, you can also check from a terminal:

```sh
adb shell fpv version
```

We'll go through the configurator properly in the next part.

**If nothing appears:**

- Try another cable. Many USB-C cables are charge-only.
- Mini B: take the TF card out and try again. A bootable card may be taking over.
- Mini A: rewrite the card, and check the SHA256 of the image first.
- Linux needs no driver. Windows 10/11 should use its built-in RNDIS driver (*expected, not yet tested*). macOS has no RNDIS driver: use the hotspot (part 8) instead.

## Checklist

- [ ] Image checked against `SHA256SUMS-images`
- [ ] Mini A: card written and booted once (the recordings partition is created on the first boot)
- [ ] Mini B: NAND flashed in maskrom mode; recordings card has **no** system on it
- [ ] http://10.0.0.1/ (or `adb shell fpv version`) shows the rkfpv version

**Next:** [Part 2: Connecting the air unit to the configurator](tutorial-02-connect-configurator.md)
