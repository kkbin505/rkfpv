# Making a release

A release is a git tag, three firmware images, and the source archive for those images, published together as a GitHub release. Alphas and betas are marked as pre-releases.

| Board | `BOARD=` | SDK board (`./build.sh lunch`) | SDK output | Release file |
|---|---|---|---|---|
| Pico Mini A (TF card; also boots a Mini B from its card) | `mini` | RV1103_Luckfox_Pico_Mini, SD_CARD | `output/image/sd_update.img` | `rkfpv-$VER-mini-a-sd_update.img` |
| Pico Mini B (SPI NAND) | `mini-b` | RV1103_Luckfox_Pico_Mini, SPI_NAND | `output/image/update.img` | `rkfpv-$VER-mini-b-update.img` |
| Pico Pro / Max (SPI NAND) | `pro` | RV1106_Luckfox_Pico_Pro_Max, SPI_NAND | `output/image/update.img` | `rkfpv-$VER-pro-update.img` |

Version names: `v0.1.0-alpha.1`, `v0.1.0-alpha.2`, ..., `v0.1.0-beta.1`, `v0.1.0`. The tag, `RKFPV_VERSION` and the file names all use the same string, with the leading `v`.

## 1. Source and SDK

```sh
cd ~/github/rkfpv
git fetch origin
git checkout main && git pull --ff-only    # the branch being released (main, unless the release notes say otherwise)
git status                                 # must be clean: release-sources.sh refuses a dirty tree
VER=v0.1.0-alpha.1
```

The SDK must be the pinned commit with rkfpv's patches (docs/build-steps.md, section 2):

```sh
luckfox/apply-sdk-patches.sh               # "already applied" for all, or applies them
git -C ../luckfox-pico rev-parse HEAD      # 824b817f889c2cbff1d48fcdb18ab494a68f69d1
```

## 2. Build the three images

```sh
make && make test SDK=../luckfox-pico && python3 configurator/check_i18n.py
```

The SDK builds one board at a time, and the drivers are built against its kernel. For each board in the table above:

```sh
cd ../luckfox-pico && ./build.sh lunch && cd ../rkfpv    # the SDK board from the table
(cd ../luckfox-pico && ./build.sh clean && ./build.sh kernel)   # when switching between RV1103 and RV1106
luckfox/build-deps.sh                                    # drivers against this kernel
RKFPV_VERSION=$VER BOARD=mini luckfox/mkoverlay.sh       # BOARD=mini / mini-b / pro
cd ../luckfox-pico && ./build.sh && cd ../rkfpv
```

Check the `mkoverlay.sh` output before building:

- `wfb key: OpenIPC default`. Never publish an image with your own key (docs/keys.md).
- `version=$VER` and `board=` the board you are building.

Copy each image out before building the next board:

```sh
mkdir -p release
cp ../luckfox-pico/output/image/sd_update.img release/rkfpv-$VER-mini-a-sd_update.img   # after BOARD=mini
cp ../luckfox-pico/output/image/update.img    release/rkfpv-$VER-mini-b-update.img      # after BOARD=mini-b
cp ../luckfox-pico/output/image/update.img    release/rkfpv-$VER-pro-update.img         # after BOARD=pro
```

## 3. Source archive

The images contain GPL and LGPL software, so the release carries its source (THIRD_PARTY_NOTICES.md):

```sh
make -C ../luckfox-pico/sysdrv/source/buildroot/buildroot-2023.02.6 legal-info
luckfox/release-sources.sh $VER
```

This writes `release/rkfpv-$VER-sources/`: the repo archive, the SDK kernel / U-Boot / board tools archive, `deps/` (wfb-ng and the drivers), the Buildroot legal-info and `SHA256SUMS`.

## 4. Smoke test the exact files

Flash the files in `release/` onto boards that were not updated by hand: a blank TF card for the Mini A, the NAND of a Mini B (SocToolKit, RV1103) and of a Pro (SocToolKit, RV1106). The Mini B must have no bootable card in the slot (a bootable card takes priority over the NAND). On each board:

- [ ] `fpv version` shows `$VER` and the right board (`mini`, `mini-b`, `pro`).
- [ ] Video reaches a ground station (PixelPilot or `gs/gs_start.sh` + `gs/view.sh`) with the default key. Antennas on the card.
- [ ] DVR records, and a recording downloads in the web configurator. Mini B / Pro: a card with no system on it, formatted with the **Format card** button first.
- [ ] USB cable: http://10.0.0.1/ opens and shows the Status tab with the hotspot password.
- [ ] BOOT button 2 s: the hotspot comes up (8812AU or 8812EU card) and the configurator works on a phone.
- [ ] Flight controller on UART3: OSD shows voltage.
- [ ] Radio commands: `remote_enabled` is `false` after flashing; `adb` over the network and SSH are not reachable.
- [ ] Mini A image in a Mini B: boots from the card (Mini A file only).

Write the result of each board into the release notes ("Tested on hardware").

## 5. Publish

`gh release create` takes files, not directories, so every file of the source archive is named explicitly, including `deps/`. File names must be unique across the release (`deps/` holds only `*.tar.gz` named after their project, which do not clash with the other files). Each file must be under 2 GB.

```sh
cd release
sha256sum rkfpv-$VER-*.img > SHA256SUMS-images
S=rkfpv-$VER-sources
cp $S/SHA256SUMS SHA256SUMS-sources                    # the sources' own list, under a unique name
git -C .. tag -a $VER -m "rkfpv $VER"
git -C .. push origin $VER
gh release create $VER --prerelease --title "rkfpv $VER" --notes-file notes.md \
	rkfpv-$VER-*.img SHA256SUMS-images \
	$S/rkfpv-$VER.tar.gz $S/luckfox-pico-*-kernel-uboot.tar.xz $S/buildroot-legal-info.tar \
	$S/README.txt SHA256SUMS-sources
gh release upload $VER $S/deps/*                      # wfb-ng and the drivers
gh release view $VER                                   # every file listed?
cd ..
```

### Release notes (`release/notes.md`)

Start from the draft in `docs/release-notes-<version>.md` (for this alpha: [release-notes-v0.1.0-alpha.1.md](release-notes-v0.1.0-alpha.1.md)) and fill in the placeholders. It must cover:

- What this is, and that it is an alpha: expect bugs, and do not rely on it where losing the picture is dangerous.
- Supported hardware: boards, camera, WiFi cards; which image for which board.
- How to flash, and a link to the quick start.
- What was tested on hardware, and what was not (known issues).
- The default key is public (docs/keys.md); radio commands are off by default.
- RF safety (no power without antennas) and that you are responsible for using channels and TX power that are legal where you fly.
- How to report a bug: `fpv version`, `fpv status` and `fpv log` output in a GitHub issue.
