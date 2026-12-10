# SPDX-License-Identifier: GPL-2.0
# Out-of-tree build of the IMX462 / IMX290 driver and the Radxa Zero 3 overlays.
#   on the board:  sudo ./install.sh   (or: make && sudo make install)
#   cross:         make KDIR=/path/to/rockchip/kernel ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-

obj-m := imx462.o

KDIR ?= /lib/modules/$(shell uname -r)/build
DTC ?= dtc
OVERLAYS := radxa-zero3-imx462 radxa-zero3-imx290

all: module dtbo

module:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

dtbo: $(OVERLAYS:=.dtbo)

%.dtbo: %.dts
	$(DTC) -@ -q -I dts -O dtb -o $@ $<

install:
	./install.sh

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(OVERLAYS:=.dtbo)

.PHONY: all module dtbo install clean
