# SPDX-License-Identifier: GPL-2.0
# Out-of-tree build of the OV9281 driver and the Radxa ZERO 3 overlay.
#   on the board:  make
#   cross:         make KDIR=/path/to/rockchip/kernel ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-

obj-m := ov9281.o

KDIR ?= /lib/modules/$(shell uname -r)/build
DTC ?= dtc
OVERLAYS := radxa-zero3-ov9281

all: module dtbo

module:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

dtbo: $(OVERLAYS:=.dtbo)

%.dtbo: %.dts
	$(DTC) -@ -q -I dts -O dtb -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(OVERLAYS:=.dtbo)

.PHONY: all module dtbo clean
