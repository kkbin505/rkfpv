# Making a release

A release is a git tag, three firmware images (Pico Mini A on a TF card, Pico Mini B on its SPI NAND, Pico Pro/Max on its SPI NAND), and the source archive for those images, published together as a GitHub release. Alphas and betas are marked as pre-releases.

Version names: `v0.1.0-alpha.1`, `v0.1.0-alpha.2`, ..., `v0.1.0-beta.1`, `v0.1.0`.

## 1. Source and SDK

```sh
cd ~/github/rkfpv
git checkout pico-pro && git pull          # the branch being released
git status                                 # must be clean
VER=v0.1.0-alpha.1
```

The SDK must be the pinned commit with rkfpv's patches (docs/build-steps.md, section 2):

```sh
luckfox/apply-sdk-patches.sh               # "already applied" for all, or applies them
git -C ../luckfox-pico rev-parse HEAD      # 824b817f889c2cbff1d48fcdb18ab494a68f69d1
```

## 2. Build both images

```sh
make && luckfox/build-deps.sh
```

The SDK builds one board at a time. For each board:

```sh
cd ../luckfox-pico && ./build.sh lunch && cd ../rkfpv    # Mini: SD card; Pro: Pro_Max SPI NAND
RKFPV_VERSION=$VER BOARD=mini luckfox/mkoverlay.sh       # BOARD=mini-b / pro for the others
cd ../luckfox-pico && ./build.sh && cd ../rkfpv
```

Check the `mkoverlay.sh` output before building:

- `wfb key: OpenIPC default`. Never publish an image with your own key (docs/keys.md).
- `version=$VER` and `board=` the right board.

Copy each image out before building the other board:

```sh
mkdir -p release
cp ../luckfox-pico/output/image/sd_update.img release/rkfpv-$VER-mini-sd_update.img   # Mini
cp ../luckfox-pico/output/image/update.img    release/rkfpv-$VER-mini-b-update.img    # Mini B
cp ../luckfox-pico/output/image/update.img    release/rkfpv-$VER-pro-update.img       # Pro
```

## 3. Source archive

The images contain GPL software, so the release carries its source (THIRD_PARTY_NOTICES.md):

```sh
make -C ../luckfox-pico/sysdrv/source/buildroot/buildroot-2023.02.6 legal-info
luckfox/release-sources.sh $VER
```

## 4. Smoke test the exact files

Flash the files in `release/` onto a blank TF card (Mini) and a Pro board, not a board that has been updated by hand. On each:

- [ ] `fpv version` shows `$VER` and the right board.
- [ ] Video reaches a ground station (PixelPilot or `gs/gs_start.sh` + `gs/view.sh`) with the default key.
- [ ] DVR records, and a recording downloads in the web configurator.
- [ ] USB cable: http://10.0.0.1/ opens and shows the Status tab.
- [ ] BOOT button 2 s: the hotspot comes up and the configurator works on a phone.
- [ ] Flight controller on UART3: OSD shows voltage.

## 5. Publish

```sh
sha256sum release/*.img > release/SHA256SUMS-images
git tag -a $VER -m "rkfpv $VER"
git push origin $VER
gh release create $VER --prerelease --title "rkfpv $VER" --notes-file release/notes.md \
	release/*.img release/SHA256SUMS-images release/rkfpv-$VER-sources/*
```

Upload `deps/` files too (`release/rkfpv-$VER-sources/deps/*`). Each GitHub release file must be under 2 GB.

### Release notes (`release/notes.md`)

- What this is, and that it is an alpha: expect bugs, and do not rely on it where losing the picture is dangerous.
- Supported hardware: board, camera, WiFi cards.
- How to flash, and a link to the quick start.
- What was tested on hardware, and what was not (known issues).
- The default key is public (docs/keys.md).
- You are responsible for using channels and TX power that are legal where you fly.
- How to report a bug: `fpv version`, `fpv status` and `fpv log` output in a GitHub issue.
