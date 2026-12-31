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

SRCS     := src/main.c src/config.c src/isp.c src/rtp_h265.c src/dvr.c src/dvr_rkmuxer.c src/osd.c src/osd_ext.c src/osd_layout.c src/telem.c src/preview.c src/frametap.c
OBJS     := $(SRCS:src/%.c=build/%.o)

all: build/rkfpv build/mavbridge build/fpvd build/dvrhttpd build/bblog build/bbsend build/bbvibe build/ftdump

# -MMD -MP: each object also depends on the headers it includes, so a
# changed struct (config.h) rebuilds every file that uses it
build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

-include $(OBJS:.o=.d)

build/rkfpv: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# no SDK libs needed
build/mavbridge: src/mavbridge.c | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ $<

# Betaflight serial blackbox logger + its loopback test sender (no SDK libs)
build/bblog: src/bblog.c src/bbdec.c src/bbdec.h src/serial.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ src/bblog.c src/bbdec.c

build/bbvibe: src/bbvibe.c src/bbdec.c src/bbdec.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ src/bbvibe.c src/bbdec.c -lm

build/bbsend: src/bbsend.c src/serial.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ $<

# simulated flight controller for the blackbox HIL test (test/bb_hil.sh); not in the image
build/bbsim: test/bbsim.c src/serial.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ $< -lm

# frame tap reader / test tool (no SDK libs)
build/ftdump: src/ftdump.c src/frametap.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ $<

build/dvrhttpd: src/dvrhttpd.c src/fpvcmd.c src/fpvcmd.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ src/dvrhttpd.c src/fpvcmd.c

build/fpvd: src/fpvd.c src/fpvcmd.c src/fpvcmd.h | build
	$(CC) $(LFS) -O2 -std=gnu99 -Wall -Wextra -march=armv7-a -mfpu=neon -mfloat-abi=hard -o $@ src/fpvd.c src/fpvcmd.c

build:
	mkdir -p build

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

build-host/bbvibe: src/bbvibe.c src/bbdec.c src/bbdec.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ src/bbvibe.c src/bbdec.c -lm

build-host/bbsend: src/bbsend.c src/serial.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $<

# simulated Betaflight serial blackbox (test/test_bbsim.sh, test/bb_hil.sh)
build-host/bbsim: test/bbsim.c src/serial.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $< -lm

build-host/ftdump: src/ftdump.c src/frametap.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ $<

build-host/test_frametap: test/test_frametap.c src/frametap.c src/frametap.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ test/test_frametap.c src/frametap.c -lpthread

build-host/dvrhttpd: src/dvrhttpd.c src/fpvcmd.c src/fpvcmd.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -o $@ src/dvrhttpd.c src/fpvcmd.c

# OSD drawing with the RGN calls stubbed (SDK headers only, no SDK libs)
build-host/test_osd: test/test_osd.c src/osd.c src/osd.h src/osd_font.h src/osd_ext.c src/osd_ext.h src/osd_layout.c src/telem.c src/config.c src/config.h | build-host
	gcc $(LFS) -std=gnu99 -Wall -Wextra -O1 -g -fsanitize=address,undefined -I$(ROCKIT)/mpi/sdk/include -o $@ test/test_osd.c src/osd.c src/osd_ext.c src/osd_layout.c src/telem.c src/config.c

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

test: build-host/test_rtp build-host/send_file build-host/mavbridge build-host/fpvd build-host/test_fpvcmd build-host/test_dvr build-host/test_config build-host/dvrhttpd build-host/test_osd build-host/test_osd_ext build-host/test_telem build-host/test_preview build-host/bblog build-host/bbsend build-host/bbsim build-host/bbvibe build-host/ftdump build-host/test_frametap build-host/test_bbdec
	./build-host/test_rtp
	./build-host/test_dvr 2>/dev/null
	./build-host/test_preview > build-host/t1.log 2>&1 || { cat build-host/t1.log; exit 1; }; tail -1 build-host/t1.log
	./build-host/test_config files/rkfpv.conf
	./build-host/test_osd build-host/osd.pgm > /dev/null && echo "osd drawing ok"
	./build-host/test_osd_ext > build-host/osd_ext.log || { cat build-host/osd_ext.log; exit 1; }; tail -1 build-host/osd_ext.log
	test/check_osd_default.sh build-host/test_osd files/fpv
	python3 -I test/test_telem.py build-host/test_telem > build-host/t2.log 2>&1 || { cat build-host/t2.log; exit 1; }; tail -1 build-host/t2.log
	python3 -I test/test_mavbridge.py build-host/mavbridge
	python3 -I test/test_mavbridge_req.py build-host/mavbridge > build-host/t3.log 2>&1 || { cat build-host/t3.log; exit 1; }; tail -1 build-host/t3.log
	test/test_fpv.sh
	mkdir -p build-host/fpvcmd && ./build-host/test_fpvcmd build-host/fpvcmd > build-host/fpvcmd.log || { cat build-host/fpvcmd.log; exit 1; }; tail -1 build-host/fpvcmd.log
	python3 -I test/test_fpvd.py build-host/fpvd files/fpv
	python3 -I test/test_switch.py build-host/fpvd > build-host/t4.log 2>&1 || { cat build-host/t4.log; exit 1; }; tail -1 build-host/t4.log
	python3 -I test/test_dvrhttpd.py build-host/dvrhttpd > build-host/t5.log 2>&1 || { cat build-host/t5.log; exit 1; }; tail -1 build-host/t5.log
	python3 -I test/test_bbdec.py build-host/test_bbdec > build-host/t6.log 2>&1 || { cat build-host/t6.log; exit 1; }; tail -1 build-host/t6.log
	python3 -I test/test_bblog.py build-host/bblog build-host/bbsend > build-host/t7.log 2>&1 || { cat build-host/t7.log; exit 1; }; tail -1 build-host/t7.log
	test/test_bbsim.sh build-host/bbsim build-host/bblog > build-host/bbsim.log || { cat build-host/bbsim.log; exit 1; }; tail -1 build-host/bbsim.log
	python3 -I test/test_bbvibe.py build-host/bbvibe build-host/bbsim > build-host/t9.log 2>&1 || { cat build-host/t9.log; exit 1; }; tail -1 build-host/t9.log
	./build-host/test_frametap build-host/ftdump > build-host/frametap.log || { cat build-host/frametap.log; exit 1; }; tail -1 build-host/frametap.log
	test/test_plugins.sh > build-host/plugins.log || { cat build-host/plugins.log; exit 1; }; grep "all passed" build-host/plugins.log
	python3 -I test/test_preview_relay.py > build-host/t8.log 2>&1 || { cat build-host/t8.log; exit 1; }; tail -1 build-host/t8.log

clean:
	rm -rf build build-host

.PHONY: all test clean
