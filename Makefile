# Cross-build rkfpv against the Luckfox Pico SDK's prebuilt media libs.
#   make                 # target binary build/rkfpv
#   make test            # host unit test of the RTP packetizer
#   make SDK=/path/to/luckfox-pico

SDK      ?= $(abspath $(CURDIR)/../luckfox-pico)
TC       := $(SDK)/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/bin
CROSS    ?= $(TC)/arm-rockchip830-linux-uclibcgnueabihf-
CC       := $(CROSS)gcc

TRIPLE   := arm-rockchip830-linux-uclibcgnueabihf
ROCKIT   := $(SDK)/media/rockit/rockit
AIQ      := $(SDK)/media/isp/release_camera_engine_rkaiq_rv1106_$(TRIPLE)
MPP      := $(SDK)/media/mpp/release_mpp_rv1106_$(TRIPLE)
RGA      := $(SDK)/media/rga/release_rga_rv1106_$(TRIPLE)
# librkmuxer (DVR): the SDK recorder; on the board it is /oem/usr/lib/librkmuxer.so
MUXER    := $(SDK)/media/common_algorithm/common_algorithm/misc

AIQ_INC  := $(AIQ)/include/rkaiq
INCS     := -I$(ROCKIT)/mpi/sdk/include \
	    -I$(AIQ_INC) -I$(AIQ_INC)/uAPI2 -I$(AIQ_INC)/common -I$(AIQ_INC)/xcore \
	    -I$(AIQ_INC)/algos -I$(AIQ_INC)/iq_parser -I$(AIQ_INC)/iq_parser_v2 \
	    -I$(AIQ_INC)/smartIr -I$(MUXER)/include

# 64-bit off_t everywhere: DVR files grow past 2 GiB (stat, Range, sendfile)
LFS      := -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE

CFLAGS   ?= -O2 -g
CFLAGS   += $(LFS) -std=gnu99 -Wall -Wextra -Wno-unused-parameter \
	    -DRV1106_RV1103 -DUAPI2 -DISP_HW_V30 -DRKPLATFORM=ON \
	    -march=armv7-a -mfpu=neon -mfloat-abi=hard $(INCS)
LDFLAGS  += -L$(ROCKIT)/lib/lib32 -L$(AIQ)/lib -L$(MPP)/lib -L$(RGA)/lib \
	    -L$(MUXER)/lib/$(TRIPLE) \
	    -Wl,-rpath-link,$(AIQ)/lib:$(MPP)/lib:$(RGA)/lib:$(ROCKIT)/lib/lib32 \
	    -Wl,-rpath,/oem/usr/lib
# rpath: on the board the Rockchip libs live in /oem/usr/lib, which the
# uClibc loader does not search (only RkEnv.sh's LD_LIBRARY_PATH adds it)
LDLIBS   := -lrockit -lrkaiq -lrockchip_mpp -lrga -lrkmuxer -lpthread -lm -lstdc++

# video code every board's video program is built from (rkfpv here, rkcam
# for the ZERO 3W): config, RTP, ISP (rkaiq), OSD drawing / layout / loop,
# telemetry. A video feature written here reaches both (docs/porting.md).
VIDEO_SHARED := src/config.c src/rtp_h265.c src/isp.c src/osd.c src/osd_run.c src/osd_ext.c \
		src/osd_layout.c src/telem.c src/frametap.c src/dvr.c src/dvr_run.c src/preview.c src/iq.c src/alink.c src/alink_run.c src/txcong.c src/txdrop.c
# rkfpv = the Luckfox backend (rockit: VI, VENC, RGN) + Luckfox-only features
SRCS     := src/main.c src/osd_rgn.c src/dvr_rkmuxer.c $(VIDEO_SHARED)
OBJS     := $(SRCS:src/%.c=build/%.o)

# ---- programs ----
# COMMON_PROGS run on every board. Each has one source list; the same
# template builds it for the Luckfox boards (armv7, build/) and the ZERO 3W
# (aarch64, build-z3w/), and luckfox/mkoverlay.sh and zero3w/mkpkg.sh install
# what `make print-common-progs` lists. A new program for all boards = add
# it here with SRC_/DEP_; nothing per board (docs/porting.md).
COMMON_PROGS := mavbridge fpvd dvrhttpd bblog bbsend ftdump
SRC_mavbridge := src/mavbridge.c
SRC_fpvd      := src/fpvd.c src/fpvcmd.c
DEP_fpvd      := src/fpvcmd.h
SRC_dvrhttpd  := src/dvrhttpd.c src/fpvcmd.c
DEP_dvrhttpd  := src/fpvcmd.h
SRC_bblog     := src/bblog.c src/bbdec.c
DEP_bblog     := src/bbdec.h src/serial.h
SRC_bbsend    := src/bbsend.c
DEP_bbsend    := src/serial.h
SRC_ftdump    := src/ftdump.c
DEP_ftdump    := src/frametap.h
# board-only: rkfpv (rockit) and bootenv (Luckfox boot env) here, rkcam
# (MPP) in the ZERO 3W section
LUCKFOX_CFLAGS := $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard

all: build/rkfpv build/bootenv $(COMMON_PROGS:%=build/%)

print-common-progs:
	@echo $(COMMON_PROGS)

# -MMD -MP: each object also depends on the headers it includes, so a
# changed struct (config.h) rebuilds every file that uses it
build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

-include $(OBJS:.o=.d)

build/rkfpv: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# simulated flight controller for the blackbox HIL test (test/bb_hil.sh); not in the image
build/bbsim: test/bbsim.c src/serial.h | build
	$(CC) $(LUCKFOX_CFLAGS) -o $@ $< -lm

# boot env editor for the video memory pool (fpv pool; Luckfox only)
build/bootenv: src/bootenv.c | build
	$(CC) $(LUCKFOX_CFLAGS) -o $@ $<

build:
	mkdir -p build

# ---- Radxa ZERO 3W (RK3566, Debian bookworm arm64): make zero3w ----
# Z3W_SYSROOT: a Debian bookworm arm64 sysroot (libc6-dev; glibc 2.36, so
#   the binaries run on Radxa OS: a newer glibc's headers pull in
#   GLIBC_2.38 symbols such as __isoc23_strtol).
# Z3W_MPP: Rockchip MPP headers (inc/) and an aarch64 librockchip_mpp.so to
#   link against; default: OpenIPC sbc-groundstations' Buildroot output for
#   radxa_zero3. On the board the library is Radxa OS's
#   /usr/lib/aarch64-linux-gnu/librockchip_mpp.so.1.
Z3W_OUT    ?= $(abspath $(CURDIR)/../openipc/sbc-groundstations/output/radxa_zero3_defconfig)
Z3W_CROSS  ?= $(Z3W_OUT)/host/bin/aarch64-none-linux-gnu-
Z3W_SYSROOT ?= $(HOME)/rkfpv-card-backup/radxa-zero3w-cli/xbuild/sysroot
Z3W_MPP_INC ?= $(firstword $(wildcard $(Z3W_OUT)/build/rockchip-mpp-*/inc))
Z3W_MPP_LIB ?= $(Z3W_OUT)/host/aarch64-buildroot-linux-gnu/sysroot/usr/lib
# Z3W_RKAIQ: Radxa OS's camera-engine-rkaiq (6.8.0-rk3568), copied from the
#   board or its image: <dir>/usr/include/rkaiq and <dir>/usr/lib/librkaiq.so
#   (zero3w/README.md). rkcam links it, like rkfpv links the SDK's rkaiq.
Z3W_RKAIQ  ?= $(HOME)/rkfpv-card-backup/radxa-zero3w-cli/xbuild/rkaiq
Z3W_AIQ_INC := $(Z3W_RKAIQ)/usr/include/rkaiq
# rkaiq's headers read these, as with the Luckfox SDK's
Z3W_AIQ_CFLAGS := -DUAPI2 -DISP_HW_V21 -DRKPLATFORM=ON -I$(Z3W_AIQ_INC) -I$(Z3W_AIQ_INC)/uAPI2 \
	-I$(Z3W_AIQ_INC)/common -I$(Z3W_AIQ_INC)/xcore -I$(Z3W_AIQ_INC)/algos -I$(Z3W_AIQ_INC)/iq_parser \
	-I$(Z3W_AIQ_INC)/iq_parser_v2 -I$(Z3W_AIQ_INC)/smartIr
# Debian multiarch layout: headers, crt files and libs under aarch64-linux-gnu/
Z3W_MA     := aarch64-linux-gnu
Z3W_CC     := $(Z3W_CROSS)gcc --sysroot=$(Z3W_SYSROOT) -isystem $(Z3W_SYSROOT)/usr/include/$(Z3W_MA) \
	      -B$(Z3W_SYSROOT)/usr/lib/$(Z3W_MA) -L$(Z3W_SYSROOT)/usr/lib/$(Z3W_MA) -L$(Z3W_SYSROOT)/lib/$(Z3W_MA)
Z3W_CFLAGS := $(LFS) -O2 -g -std=gnu99 -Wall -Wextra -Wno-unused-parameter

zero3w: build-z3w/rkcam $(COMMON_PROGS:%=build-z3w/%)

build-z3w:
	mkdir -p build-z3w

# <rockchip/rk_mpi.h> as installed: the MPP source tree's inc/ has no prefix
build-z3w/inc/rockchip: | build-z3w
	@[ -d "$(Z3W_MPP_INC)" ] || { echo "Z3W_MPP_INC: no MPP headers ($(Z3W_MPP_INC))"; exit 1; }
	mkdir -p build-z3w/inc && ln -sfn $(Z3W_MPP_INC) $@

# rkcam = the ZERO 3W's video backend (V4L2 + MPP, encoder OSD) around the
# shared video code
# VIDEO_SHARED (top of the file): the same files rkfpv is built from
RKCAM_SRCS   := src/rkcam.c src/osd_mpp.c src/dvr_lavf.c $(VIDEO_SHARED)
build-z3w/rkcam: $(RKCAM_SRCS) $(wildcard src/*.h) | build-z3w/inc/rockchip
	@[ -f "$(Z3W_RKAIQ)/usr/lib/librkaiq.so" ] || { echo "Z3W_RKAIQ: no librkaiq.so in $(Z3W_RKAIQ)/usr/lib (zero3w/README.md)"; exit 1; }
	$(Z3W_CC) $(Z3W_CFLAGS) -Isrc -Ibuild-z3w/inc $(Z3W_AIQ_CFLAGS) -o $@ $(RKCAM_SRCS) \
		-L$(Z3W_MPP_LIB) -L$(Z3W_RKAIQ)/usr/lib -Wl,--allow-shlib-undefined -lrockchip_mpp -lrkaiq -lavformat -lavcodec -lavutil -lpthread

# every COMMON_PROGS program, for both targets
define common_prog
build/$(1): $$(SRC_$(1)) $$(DEP_$(1)) | build
	$$(CC) $$(LUCKFOX_CFLAGS) -o $$@ $$(SRC_$(1))
build-z3w/$(1): $$(SRC_$(1)) $$(DEP_$(1)) | build-z3w
	$$(Z3W_CC) $$(Z3W_CFLAGS) -o $$@ $$(SRC_$(1))
endef
$(foreach p,$(COMMON_PROGS),$(eval $(call common_prog,$(p))))

# ---- host tests ----
build-host:
	mkdir -p build-host

build-host/test_rtp: test/test_rtp_h265.c src/rtp_h265.c | build-host
	gcc $(LFS) -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $^

build-host/send_file: test/send_file.c src/rtp_h265.c | build-host
	gcc $(LFS) -Wall -Wextra -O2 -o $@ $^

build-host/mavbridge: src/mavbridge.c | build-host
	gcc $(LFS) -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $<

build-host/test_dvr: test/test_dvr.c src/dvr.c src/dvr.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -Wno-format-truncation -O1 -g -fsanitize=address,undefined -pthread -o $@ test/test_dvr.c src/dvr.c

build-host/test_config: test/test_config.c src/config.c src/config.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -Isrc -o $@ test/test_config.c src/config.c

build-host/bblog: src/bblog.c src/bbdec.c src/bbdec.h src/serial.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ src/bblog.c src/bbdec.c

build-host/test_bbdec: test/test_bbdec.c src/bbdec.c src/bbdec.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_bbdec.c src/bbdec.c

build-host/bbsend: src/bbsend.c src/serial.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $<

# simulated Betaflight serial blackbox (test/test_bbsim.sh, test/bb_hil.sh)
build-host/bbsim: test/bbsim.c src/serial.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $< -lm

build-host/ftdump: src/ftdump.c src/frametap.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $<

build-host/test_frametap: test/test_frametap.c src/frametap.c src/frametap.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_frametap.c src/frametap.c -lpthread

build-host/bootenv: src/bootenv.c | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $<

build-host/dvrhttpd: src/dvrhttpd.c src/fpvcmd.c src/fpvcmd.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ src/dvrhttpd.c src/fpvcmd.c

# OSD drawing with the RGN calls stubbed (SDK headers only, no SDK libs)
build-host/test_osd: test/test_osd.c src/osd.c src/osd.h src/osd_rgn.c src/osd_rgn.h src/osd_font.h src/osd_ext.c src/osd_ext.h src/osd_layout.c src/telem.c src/config.c src/config.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -I$(ROCKIT)/mpi/sdk/include -o $@ test/test_osd.c src/osd.c src/osd_rgn.c src/osd_run.c src/osd_ext.c src/osd_layout.c src/telem.c src/config.c

build-host/test_osd_ext: test/test_osd_ext.c src/osd_ext.c src/osd_ext.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_osd_ext.c src/osd_ext.c

build-host/test_telem: test/test_telem.c src/telem.c src/telem.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_telem.c src/telem.c

build-host/test_preview: test/test_preview.c src/preview.c src/preview.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_preview.c src/preview.c

build-host/test_fpvcmd: test/test_fpvcmd.c src/fpvcmd.c src/fpvcmd.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_fpvcmd.c src/fpvcmd.c

build-host/fpvd: src/fpvd.c src/fpvcmd.c src/fpvcmd.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ src/fpvd.c src/fpvcmd.c

build-host/test_alink: test/test_alink.c src/alink.c | build-host
	gcc -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -Isrc -o $@ $^

build-host/test_alink_run: test/test_alink_run.c src/alink_run.c src/alink.c src/txcong.c src/config.c | build-host
	gcc -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -Isrc -o $@ $^ -lpthread

build-host/test_txdrop: test/test_txdrop.c src/txdrop.c src/txdrop.h | build-host
	gcc -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -Isrc -o $@ test/test_txdrop.c src/txdrop.c

test: build-host/test_txdrop build-host/test_rtp build-host/send_file build-host/mavbridge build-host/fpvd build-host/test_fpvcmd build-host/test_dvr build-host/test_config build-host/dvrhttpd build-host/test_osd build-host/test_osd_ext build-host/test_telem build-host/test_preview build-host/bblog build-host/bbsend build-host/bbsim build-host/ftdump build-host/test_frametap build-host/test_bbdec build-host/bootenv build-host/test_alink build-host/test_alink_run
	./build-host/test_rtp
	./build-host/test_alink files/txprofiles.conf
	./build-host/test_alink_run files/txprofiles.conf 2> /dev/null
	./build-host/test_txdrop
	./build-host/test_alink_run files/txprofiles.conf zero3w/txprofiles.conf 2> /dev/null
	python3 -I test/test_alink_gs.py
	@# shared programs must build for every board: aarch64 too when its toolchain is here
	@if [ -x "$(Z3W_CROSS)gcc" ] && [ -d "$(Z3W_SYSROOT)" ]; then $(MAKE) -s zero3w && echo "zero3w build: ok"; \
	else echo "zero3w build: skipped (no aarch64 toolchain: Z3W_OUT / Z3W_SYSROOT)"; fi
	./build-host/test_dvr 2>/dev/null
	./build-host/test_preview > build-host/t1.log 2>&1 || { cat build-host/t1.log; exit 1; }; tail -1 build-host/t1.log
	./build-host/test_config files/rkfpv.conf
	test/test_boards.sh > build-host/boards.log || { cat build-host/boards.log; exit 1; }; tail -1 build-host/boards.log
	./build-host/test_osd build-host/osd.pgm > /dev/null && echo "osd drawing ok"
	./build-host/test_osd_ext > build-host/osd_ext.log || { cat build-host/osd_ext.log; exit 1; }; tail -1 build-host/osd_ext.log
	test/check_osd_default.sh build-host/test_osd files/fpv
	python3 -I test/test_telem.py build-host/test_telem > build-host/t2.log 2>&1 || { cat build-host/t2.log; exit 1; }; tail -1 build-host/t2.log
	python3 -I test/test_mavbridge.py build-host/mavbridge
	python3 -I test/test_mavbridge_req.py build-host/mavbridge > build-host/t3.log 2>&1 || { cat build-host/t3.log; exit 1; }; tail -1 build-host/t3.log
	test/test_fpv.sh
	python3 -I test/test_bootenv.py build-host/bootenv > build-host/bootenv.log || { cat build-host/bootenv.log; exit 1; }; tail -1 build-host/bootenv.log
	mkdir -p build-host/fpvcmd && ./build-host/test_fpvcmd build-host/fpvcmd > build-host/fpvcmd.log || { cat build-host/fpvcmd.log; exit 1; }; tail -1 build-host/fpvcmd.log
	python3 -I test/test_fpvd.py build-host/fpvd files/fpv
	python3 -I test/test_switch.py build-host/fpvd > build-host/t4.log 2>&1 || { cat build-host/t4.log; exit 1; }; tail -1 build-host/t4.log
	python3 -I test/test_dvrhttpd.py build-host/dvrhttpd > build-host/t5.log 2>&1 || { cat build-host/t5.log; exit 1; }; tail -1 build-host/t5.log
	python3 -I test/test_bbdec.py build-host/test_bbdec > build-host/t6.log 2>&1 || { cat build-host/t6.log; exit 1; }; tail -1 build-host/t6.log
	python3 -I test/test_bblog.py build-host/bblog build-host/bbsend > build-host/t7.log 2>&1 || { cat build-host/t7.log; exit 1; }; tail -1 build-host/t7.log
	test/test_bbsim.sh build-host/bbsim build-host/bblog > build-host/bbsim.log || { cat build-host/bbsim.log; exit 1; }; tail -1 build-host/bbsim.log
	./build-host/test_frametap build-host/ftdump > build-host/frametap.log || { cat build-host/frametap.log; exit 1; }; tail -1 build-host/frametap.log
	test/test_plugins.sh > build-host/plugins.log || { cat build-host/plugins.log; exit 1; }; grep "all passed" build-host/plugins.log
	python3 -I test/test_preview_relay.py > build-host/t8.log 2>&1 || { cat build-host/t8.log; exit 1; }; tail -1 build-host/t8.log
	python3 -I test/test_rkfpvconf.py > build-host/t9.log 2>&1 || { cat build-host/t9.log; exit 1; }; tail -1 build-host/t9.log

clean:
	rm -rf build build-host

.PHONY: all test clean zero3w print-common-progs
