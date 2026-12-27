# OV9281 camera on Radxa ZERO 3W (RK3566)

Mono, global shutter, 2-lane Raspberry Pi style module (I2C 0x60, 24 MHz crystal). Tested on a ZERO 3W, kernel 6.1.84-10-rk2410-nocsf: 1280x720 at 60 fps through rkisp + rkaiq + rkcam.

- `ov9281.c`: Rockchip's driver (radxa/kernel, linux-6.1-stan-rkr4.1) with the changes listed at its top. Modes 1280x720 (default) and 1280x800. Module parameter `max_fps=120` for 120 fps (not tested in this form).
- `radxa-zero3-ov9281.dts`: the overlay.
- `mkiq.py`: makes the IQ file from the IMX462 one. Exposure, gain and black level are the OV9281's; noise reduction, sharpening and gamma are not tuned.
- GPL-2.0 (see `LICENSE`).

## Install (on the board, as root)
```sh
make
install -m 644 ov9281.ko /lib/modules/$(uname -r)/extra/ && depmod -a
install -m 644 radxa-zero3-ov9281.dtbo /boot/dtbo/
python3 mkiq.py /etc/iqfiles/imx462_WS-IMX462-A_default.json /etc/iqfiles/ov9281_RPI-OV9281_default.json
```
Then put `radxa-zero3-ov9281.dtbo` in place of `radxa-zero3-imx462.dtbo` in `/boot/extlinux/extlinux.conf`, disable the IMX462 overlay in `/boot/dtbo` (rename it), and reboot. `/usr/bin/fpv-air` must be the version that knows the OV9281's size.

With rkfpv, the package (`zero3w/mkpkg.sh`, then `zero3w/install.sh`) installs all of this, and `fpv set video_mode 720p60 camera ov9281` switches the overlay in `extlinux.conf`. Then reboot.
