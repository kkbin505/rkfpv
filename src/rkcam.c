/*
 * rkcam: camera -> H.265 -> RTP for the Radxa ZERO 3W (RK3566), the video
 * program of BOARD=zero3w (rkfpv's counterpart on the Luckfox boards).
 *
 *   V4L2 capture (rkisp mainpath, NV12, mmap buffers exported as dmabuf)
 *   -> MPP hardware encoder, zero copy (the encoder reads the ISP buffer)
 *   -> RTP H.265 (src/rtp_h265.c) -> UDP (wfb_tx -u port)
 *
 *   rkcam [-c /etc/rkfpv.conf] [-d /dev/videoN] [-i iqdir] [-n] [-s key=value ...] [-v]
 *
 * Settings come from rkfpv.conf (same keys and parser as rkfpv): size, fps,
 * rc, bitrate, max_bitrate, gop, stat_time, slice_bytes, intra_refresh, pkt_size, pt, dst, port, stats, mirror,
 * flip and the isp_* image controls. -s overrides one key. SIGHUP reloads
 * the file and applies the encoder keys (rc, bitrate, max_bitrate, gop,
 * stat_time) and
 * the isp_* controls live; the rest needs a restart.
 *
 * The ISP: rkaiq runs inside rkcam (src/isp.c, the same code as rkfpv on the
 * Luckfox boards), with the stock IQ files in -i (default /etc/iqfiles) or
 * iq_dir's custom copy (fpv iq, /userdata/iq) with rkfpv's fallback to the
 * stock files (iq.c, /tmp/isp.status), so
 * rkaiq_3A_server must not run. It starts before the stream and also sets
 * mirror / flip. -n: no rkaiq here (rkaiq_3A_server runs it; no isp_*
 * controls), the fallback fpv-air uses after exit code 4.
 * The OSD (osd = 1): the same drawing, layout, MAVLink telemetry (udp
 * 14560 from mavbridge) and external shapes (osd_ext_port) as rkfpv
 * (osd.c, osd_layout.c, osd_run.c); the encoder blends it (osd_mpp.c).
 *
 * The frame tap (frame_tap = 1): a grey copy of the picture in
 * /dev/shm/rkfpv-frame for programs on the board (rkfpv-pro), frame_tap_fps
 * times a second, every frame_tap_scale-th pixel: frametap.c, the same
 * writer and file as rkfpv, so the same readers work.
 *
 * DVR (dvr = 1): the radio stream, recorded into dvr_dir (dvr_lavf.c:
 * fragmented MP4 or TS through FFmpeg), with the same control loop as rkfpv
 * (dvr_run.c): SIGUSR1 / SIGUSR2 start / stop, /tmp/dvr.status, arm /
 * disarm from bblog (SIGRTMIN, +1) or the telemetry (dvr_trigger = arm).
 * The ZERO 3W records into a directory of its root filesystem: fpv-air
 * passes dvr_need_mount=0 and dvr_min_free keeps the system's room.
 * Preview (preview_port, 127.0.0.1 only): the stream for the configurator's
 * wired preview, as rkfpv (preview.c).
 *
 * Adaptive link (link_control = alink): MCS, FEC and bitrate follow the
 * ground's reports, the same code as rkfpv (alink.c, alink_run.c).
 *
 * Exit codes: 3 = camera / stream stalled (restart the pipeline), 4 = rkaiq
 * did not start (IQ file?), 1 = other error.
 *
 * Stats every `stats` seconds on stderr, in rkfpv's format (fpv status):
 *   stats: 60.0 fps, 3501 kbps, max frame 41230 B, 420 pkt/s, send errors 0 | latency avg 21.3 max 27.9 ms | exp 8.3 ms gain 2.1x
 */
#include "alink_run.h"
#include "config.h"
#include "dvr.h"
#include "dvr_run.h"
#include "frametap.h"
#include "iq.h"
#include "isp.h"
#include "osd_mpp.h"
#include "osd_run.h"
#include "txdrop.h"
#include "preview.h"
#include "rtp_h265.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <rockchip/rk_mpi.h>
#include <rockchip/mpp_buffer.h>
#include <rockchip/mpp_frame.h>
#include <rockchip/mpp_packet.h>
#include <rockchip/rk_venc_cfg.h>

#define NBUF 4
#define MAX_W 1920      /* IMX462 / IMX290: full readout, no larger mode */
#define MAX_H 1080
#define MAX_FPS 120     /* OV9281 at 720p; which camera reads how fast is
                         * fpv set's check (boards/zero3w.conf CAMERA_MAX) */
#define MAX_OVERRIDES 32

static volatile sig_atomic_t stop, reload;
static void on_stop(int s) { (void)s; stop = 1; }
static void on_hup(int s) { (void)s; reload = 1; }
/* fpv dvr start / stop, bblog's arm / disarm */
static void on_dvr(int s) { dvr_run_signal(s); }

extern const dvr_writer dvr_lavf;

static int xioctl(int fd, unsigned long req, void *arg)
{
	int r;
	do r = ioctl(fd, req, arg); while (r < 0 && errno == EINTR);
	return r;
}

static uint64_t now_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* The FC's arm state for other programs (fpv-air's hotspot), once a second:
 * armed=1|0, or -1 when no FC heartbeat has come yet; age_ms = how long ago
 * the last valid FC message came (MAVLink telemetry, udp 14560) */
#define FC_STATUS "/tmp/fc.status"
static void fc_status(const osd_run_t *r, uint64_t now)
{
	const telem_t *t = &r->telem;
	FILE *f = fopen(FC_STATUS ".tmp", "w");
	if (!f)
		return;
	uint64_t ms = now / 1000;
	fprintf(f, "armed=%d age_ms=%llu\n", t->have_hb ? t->armed : -1,
		t->last_ms ? (unsigned long long)(ms > t->last_ms ? ms - t->last_ms : 0) : 0ULL);
	fclose(f);
	rename(FC_STATUS ".tmp", FC_STATUS);
}

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* the ISP main path's video node: /sys/class/video4linux/videoN/name */
static int find_mainpath(char *dev, size_t n)
{
	DIR *d = opendir("/sys/class/video4linux");
	struct dirent *e;
	int found = 0;

	if (!d)
		return -1;
	while (!found && (e = readdir(d))) {
		char p[300], name[64] = "";
		if (strncmp(e->d_name, "video", 5))
			continue;
		snprintf(p, sizeof p, "/sys/class/video4linux/%s/name", e->d_name);
		FILE *f = fopen(p, "r");
		if (!f)
			continue;
		if (fgets(name, sizeof name, f) && !strncmp(name, "rkisp_mainpath", 14)) {
			snprintf(dev, n, "/dev/%.32s", e->d_name);
			found = 1;
		}
		fclose(f);
	}
	closedir(d);
	return found ? 0 : -1;
}

/* file, then the -s overrides */
static void load(rkfpv_config_t *c, const char *path, char **ov, int nov)
{
	config_defaults(c);
	config_load_file(c, path);
	for (int i = 0; i < nov; i++) {
		char k[64];
		const char *eq = strchr(ov[i], '=');
		int kl = eq ? (int)(eq - ov[i]) : 0;
		if (kl > 0 && kl < (int)sizeof k) {
			memcpy(k, ov[i], kl);
			k[kl] = '\0';
			if (!config_set(c, k, eq + 1))
				continue;
		}
		fprintf(stderr, "rkcam: bad override '%s' ignored\n", ov[i]);
	}
	/* what this camera can deliver; anything else starts a mode that works */
	if (c->width > MAX_W || c->height > MAX_H || c->width % 2 || c->height % 2 ||
	    c->fps > MAX_FPS) {
		fprintf(stderr, "rkcam: WARNING: size %dx%d fps %d not possible (max %dx%d, %d fps); "
			"using 1280x720 at 30 fps\n", c->width, c->height, c->fps, MAX_W, MAX_H, MAX_FPS);
		c->width = 1280;
		c->height = 720;
		c->fps = 30;
	}
	/* last: it follows the fps, which may have changed above (rkfpv does
	 * this in config_check(), whose sensor rules are the SC3336's) */
	int gop = config_gop(c);
	if (c->gop != GOP_AUTO && c->gop != gop)
		fprintf(stderr, "rkcam: gop %d is less than 2 keyframes a second at %d fps; using %d\n",
			c->gop, c->fps, gop);
	c->gop = gop;
}

/* rate control: CBR within 1/16 of the target; VBR between half the
 * average and max_bitrate (0 = 3/2 of the average, as rkfpv) */
static void set_rc(MppEncCfg cfg, const rkfpv_config_t *c)
{
	int bps = c->bitrate_kbps * 1000;

	if (c->rc == RC_VBR) {
		int max = c->max_bitrate_kbps ? c->max_bitrate_kbps * 1000 : bps / 2 * 3;
		if (max < bps)
			max = bps;
		mpp_enc_cfg_set_s32(cfg, "rc:mode", MPP_ENC_RC_MODE_VBR);
		mpp_enc_cfg_set_s32(cfg, "rc:bps_target", bps);
		mpp_enc_cfg_set_s32(cfg, "rc:bps_max", max);
		mpp_enc_cfg_set_s32(cfg, "rc:bps_min", bps / 2);
	} else {
		mpp_enc_cfg_set_s32(cfg, "rc:mode", MPP_ENC_RC_MODE_CBR);
		mpp_enc_cfg_set_s32(cfg, "rc:bps_target", bps);
		mpp_enc_cfg_set_s32(cfg, "rc:bps_max", bps / 16 * 17);
		mpp_enc_cfg_set_s32(cfg, "rc:bps_min", bps / 16 * 15);
	}
	mpp_enc_cfg_set_s32(cfg, "rc:gop", c->gop);
	/* rate-control window (stat_time): short = smaller per-second peaks */
	mpp_enc_cfg_set_s32(cfg, "rc:stats_time", c->stat_time);
}

/* slices and rolling intra refresh (venc_adv), set once at the start like
 * rkfpv: slice_bytes = most bytes per slice (1300 = one per radio packet,
 * so a lost packet costs a strip, not the frame); intra_refresh = macroblock
 * rows refreshed per frame (instead of an IDR every gop) */
static void set_adv(MppEncCfg cfg, const rkfpv_config_t *c)
{
	if (c->slice_bytes > 0) {
		mpp_enc_cfg_set_u32(cfg, "split:mode", MPP_ENC_SPLIT_BY_BYTE);
		mpp_enc_cfg_set_u32(cfg, "split:arg", (RK_U32)c->slice_bytes);
	}
	if (c->intra_refresh > 0) {
		mpp_enc_cfg_set_u32(cfg, "rc:refresh_en", 1);
		mpp_enc_cfg_set_u32(cfg, "rc:refresh_mode", MPP_ENC_RC_INTRA_REFRESH_ROW);
		mpp_enc_cfg_set_u32(cfg, "rc:refresh_num", (RK_U32)c->intra_refresh);
	}
}

/* adaptive link: the running config with another bitrate */
typedef struct {
	MppCtx ctx;
	MppApi *mpi;
	MppEncCfg cfg;
	const rkfpv_config_t *c;
} venc_ref_t;

static int alink_kbps(void *ctx, int kbps)
{
	const venc_ref_t *v = ctx;
	rkfpv_config_t c = *v->c;
	c.bitrate_kbps = kbps;
	c.max_bitrate_kbps = 0;         /* VBR peak scales with it */
	set_rc(v->cfg, &c);
	return v->mpi->control(v->ctx, MPP_ENC_SET_CFG, v->cfg);
}

/* the ground lost packets and asks for a keyframe. With intra refresh on,
 * the picture repairs itself within a gop (half a second at most), and a
 * big IDR on a link that just lost packets only adds delay. After a
 * fallback it is sent all the same: the picture may be gone for longer. */
static void alink_idr(void *ctx, int fallback)
{
	const venc_ref_t *v = ctx;
	if (v->c->intra_refresh > 0 && !fallback)
		return;
	v->mpi->control(v->ctx, MPP_ENC_SET_IDR_FRAME, NULL);
	fprintf(stderr, "alink: keyframe%s\n", fallback ? ", no reports" : " requested by the ground station");
}

static void usage(void)
{
	fprintf(stderr, "usage: rkcam [-c rkfpv.conf] [-d /dev/videoN] [-i iqdir] [-n] [-s key=value ...] [-v]\n");
}

int main(int argc, char **argv)
{
	const char *conf = "/etc/rkfpv.conf";
	/* the IQ files' place on Radxa OS; rkfpv.conf's iq_dir is the Luckfox one */
	const char *iq_dir = "/etc/iqfiles";
	char dev[64] = "";
	char *ov[MAX_OVERRIDES];
	int nov = 0, verbose = 0, use_isp = 1, o;

	while ((o = getopt(argc, argv, "c:d:i:ns:v")) != -1) {
		switch (o) {
		case 'c': conf = optarg; break;
		case 'd': snprintf(dev, sizeof dev, "%s", optarg); break;
		case 'i': iq_dir = optarg; break;
		case 'n': use_isp = 0; break;
		case 's':
			if (nov < MAX_OVERRIDES)
				ov[nov++] = optarg;
			break;
		case 'v': verbose = 1; break;
		default: usage(); return 2;
		}
	}
	rkfpv_config_t c;
	load(&c, conf, ov, nov);
	if (!c.stats_interval && verbose)
		c.stats_interval = 5;
	if (!*dev && find_mainpath(dev, sizeof dev)) {
		fprintf(stderr, "rkcam: no rkisp_mainpath video node (camera not detected?)\n");
		return 3;
	}

	struct sigaction sa = { .sa_handler = on_stop };
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sa.sa_handler = on_hup;
	sigaction(SIGHUP, &sa, NULL);
	sa.sa_handler = on_dvr;
	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR2, &sa, NULL);
	sigaction(SIGRTMIN, &sa, NULL);
	sigaction(SIGRTMIN + 1, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	rtp_h265_t rtp;
	if (rtp_h265_open(&rtp, c.dst_ip, c.dst_port, c.pkt_size)) {
		fprintf(stderr, "rkcam: cannot open udp %s:%d\n", c.dst_ip, c.dst_port);
		return 1;
	}
	rtp.pt = c.pt;
	const int w = c.width, h = c.height, fps = c.fps;

	/* rkaiq before the stream starts (it prepares the ISP for the sensor
	 * mode); mirror / flip through rkaiq, which also fixes the Bayer order */
	if (use_isp) {
		/* iq_dir: the stock files (or the Luckfox path of a shared
		 * default) or the custom copy */
		const char *dir = c.iq_dir[0] && strcmp(c.iq_dir, "/oem/usr/share/iqfiles") ? c.iq_dir : iq_dir;
		int r = iq_start(dir, iq_dir, fps, c.mirror, c.flip, c.sensor_w, c.sensor_h);
		if (r) {
			fprintf(stderr, "rkcam: rkaiq did not start (%s)\n",
				r == ISP_ERR_SENSOR ? "no sensor" : "IQ file in the IQ dir?");
			return r == ISP_ERR_SENSOR ? 3 : 4;
		}
		isp_apply(&c.isp);
	}

	/* V4L2 */
	int fd = open(dev, O_RDWR | O_NONBLOCK);
	if (fd < 0) { perror(dev); return 3; }
	struct v4l2_format fmt = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE };
	fmt.fmt.pix_mp.width = w;
	fmt.fmt.pix_mp.height = h;
	fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
	fmt.fmt.pix_mp.num_planes = 1;
	if (xioctl(fd, VIDIOC_S_FMT, &fmt) < 0) { perror("S_FMT"); return 1; }
	int stride = fmt.fmt.pix_mp.plane_fmt[0].bytesperline;
	int size = fmt.fmt.pix_mp.plane_fmt[0].sizeimage;
	if ((int)fmt.fmt.pix_mp.width != w || (int)fmt.fmt.pix_mp.height != h) {
		fprintf(stderr, "rkcam: driver gave %ux%u for %dx%d\n",
			fmt.fmt.pix_mp.width, fmt.fmt.pix_mp.height, w, h);
		return 1;
	}
	struct v4l2_requestbuffers rb = { .count = NBUF, .type = fmt.type, .memory = V4L2_MEMORY_MMAP };
	if (xioctl(fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 3) { perror("REQBUFS"); return 1; }
	if (rb.count > NBUF)
		rb.count = NBUF;

	/* MPP encoder */
	MppCtx ctx;
	MppApi *mpi;
	if (mpp_create(&ctx, &mpi) || mpp_init(ctx, MPP_CTX_ENC, MPP_VIDEO_CodingHEVC)) {
		fprintf(stderr, "rkcam: mpp init failed\n");
		return 1;
	}
	MppEncCfg cfg;
	mpp_enc_cfg_init(&cfg);
	mpi->control(ctx, MPP_ENC_GET_CFG, cfg);
	mpp_enc_cfg_set_s32(cfg, "prep:width", w);
	mpp_enc_cfg_set_s32(cfg, "prep:height", h);
	mpp_enc_cfg_set_s32(cfg, "prep:hor_stride", stride);
	mpp_enc_cfg_set_s32(cfg, "prep:ver_stride", h);
	mpp_enc_cfg_set_s32(cfg, "prep:format", MPP_FMT_YUV420SP);
	mpp_enc_cfg_set_s32(cfg, "rc:fps_in_flex", 0);
	mpp_enc_cfg_set_s32(cfg, "rc:fps_in_num", fps);
	mpp_enc_cfg_set_s32(cfg, "rc:fps_in_denorm", 1);
	mpp_enc_cfg_set_s32(cfg, "rc:fps_out_flex", 0);
	mpp_enc_cfg_set_s32(cfg, "rc:fps_out_num", fps);
	mpp_enc_cfg_set_s32(cfg, "rc:fps_out_denorm", 1);
	mpp_enc_cfg_set_s32(cfg, "codec:type", MPP_VIDEO_CodingHEVC);
	set_rc(cfg, &c);
	set_adv(cfg, &c);
	if (mpi->control(ctx, MPP_ENC_SET_CFG, cfg)) {
		fprintf(stderr, "rkcam: encoder config rejected\n");
		return 1;
	}
	if (c.slice_bytes > 0 || c.intra_refresh > 0)
		fprintf(stderr, "rkcam: slices %d bytes, intra refresh %d rows\n", c.slice_bytes, c.intra_refresh);
	MppEncHeaderMode hm = MPP_ENC_HEADER_MODE_EACH_IDR;	/* VPS/SPS/PPS before every IDR */
	mpi->control(ctx, MPP_ENC_SET_HEADER_MODE, &hm);

	/* OSD: blended by the encoder; a failure only costs the OSD */
	osd_t *osd = c.osd ? osd_mpp_create(ctx, mpi, w, h) : NULL;
	if (c.osd && !osd)
		fprintf(stderr, "rkcam: no OSD (the video runs without it)\n");
	/* DVR: the radio stream; nothing allocated with dvr = 0 */
	static dvr_run_t drun;
	const char *dvr_off = "off";
	dvr_t *dvr = NULL;
	if (dvr_run_wanted(&c, &dvr_off)) {
		dvr = dvr_run_make(&c, &dvr_lavf, w, h, fps, c.bitrate_kbps);
		if (!dvr)
			fprintf(stderr, "dvr: cannot start (out of memory?)\n");
		else if (c.dvr_width > 0)
			fprintf(stderr, "dvr: dvr_size %dx%d: no second encoder on this board, recording the radio stream\n",
				c.dvr_width, c.dvr_height);
	}
	dvr_run_begin(&drun, &c, dvr, dvr_off);
	preview_t pv;
	preview_open(&pv, "127.0.0.1", c.preview_port);

	venc_ref_t venc = { ctx, mpi, cfg, &c };
	static alink_run_t al;
	alink_run_open(&al, &c, (alink_ops_t){ alink_kbps, alink_idr, &venc });

	static osd_run_t orun;          /* ~5 KB: not on the stack */
	/* the telemetry is also dvr_trigger = arm's arm source, and always read
	 * for FC_STATUS (the hotspot turns off while the FC is armed) */
	osd_run_open(&orun, osd != NULL, 1, c.osd_ext_port, c.osd_ext_ttl_ms, now_us());
	uint64_t fc_next = 0;
	uint64_t osd_worst = 0;
	txdrop_t txd;
	txdrop_init(&txd);

	/* frame tap: the CPU reads the Y plane of the same buffers */
	frametap_t *tap = NULL;
	void *ymap[NBUF] = { 0 };
	size_t ymap_len[NBUF] = { 0 };
	uint64_t tap_period = 0, tap_next = 0;
	if (c.frame_tap) {
		tap = frametap_create(FRAMETAP_PATH, w, h, c.frame_tap_scale);
		if (tap) {
			tap_period = 1000000u / (unsigned)c.frame_tap_fps;
			fprintf(stderr, "frame tap: %dx%d / %d -> %s, %d fps\n", w, h,
				c.frame_tap_scale, FRAMETAP_PATH, c.frame_tap_fps);
		} else
			fprintf(stderr, "frame tap: cannot create %s (the video runs without it)\n",
				FRAMETAP_PATH);
	}

	/* export capture buffers as dmabuf and import them into MPP */
	MppBuffer mbuf[NBUF] = { 0 };
	for (unsigned i = 0; i < rb.count; i++) {
		struct v4l2_plane pl[1] = { 0 };
		struct v4l2_buffer b = { .type = fmt.type, .memory = V4L2_MEMORY_MMAP, .index = i,
					 .m.planes = pl, .length = 1 };
		if (tap) {
			struct v4l2_plane qp[1] = { 0 };
			struct v4l2_buffer q = { .type = fmt.type, .memory = V4L2_MEMORY_MMAP, .index = i,
						 .m.planes = qp, .length = 1 };
			if (xioctl(fd, VIDIOC_QUERYBUF, &q) == 0) {
				void *m = mmap(NULL, qp[0].length, PROT_READ, MAP_SHARED, fd,
					       qp[0].m.mem_offset);
				if (m != MAP_FAILED) {
					ymap[i] = m;
					ymap_len[i] = qp[0].length;
				}
			}
			if (!ymap[i]) {
				fprintf(stderr, "frame tap: cannot map capture buffer %u, tap off\n", i);
				frametap_destroy(tap);
				tap = NULL;
			}
		}
		struct v4l2_exportbuffer ex = { .type = fmt.type, .index = i, .plane = 0, .flags = O_CLOEXEC };
		if (xioctl(fd, VIDIOC_EXPBUF, &ex) < 0) { perror("EXPBUF"); return 1; }
		MppBufferInfo info = { 0 };
		info.type = MPP_BUFFER_TYPE_EXT_DMA;
		info.fd = ex.fd;
		info.size = size;
		info.index = i;
		if (mpp_buffer_import(&mbuf[i], &info)) { fprintf(stderr, "rkcam: mpp_buffer_import failed\n"); return 1; }
		if (xioctl(fd, VIDIOC_QBUF, &b) < 0) { perror("QBUF"); return 1; }
	}
	enum v4l2_buf_type type = fmt.type;
	if (xioctl(fd, VIDIOC_STREAMON, &type) < 0) { perror("STREAMON"); return 1; }
	fprintf(stderr, "rkcam: %s %dx%d stride %d, %d fps, %s %d kbit/s, gop %d, pt %d -> udp %s:%d, "
		"%u buffers, zero copy\n", dev, w, h, stride, fps, c.rc == RC_VBR ? "vbr" : "cbr",
		c.bitrate_kbps, c.gop, c.pt, c.dst_ip, c.dst_port, rb.count);

	uint64_t n = 0, frames = 0, bytes = 0, max_frame = 0, pkts0 = 0;
	int got_first = 0;
	double t0 = now_ms(), lat_sum = 0, lat_max = 0;
	int idle = 0, rc = 0;
	while (!stop) {
		if (reload) {
			reload = 0;
			rkfpv_config_t nc;
			load(&nc, conf, ov, nov);
			if (nc.fps != fps)	/* nc.gop is for the fps after the restart */
				nc.gop = c.gop;
			set_rc(cfg, &nc);
			/* MPP 1.5.0 stops refreshing for good when gop grows with
			 * intra refresh on (not even an IDR brings it back):
			 * switch the refresh off and on around the change */
			if (c.intra_refresh > 0 && nc.gop != c.gop) {
				mpp_enc_cfg_set_u32(cfg, "rc:refresh_en", 0);
				mpi->control(ctx, MPP_ENC_SET_CFG, cfg);
				mpp_enc_cfg_set_u32(cfg, "rc:refresh_en", 1);
			}
			if (mpi->control(ctx, MPP_ENC_SET_CFG, cfg)) {
				fprintf(stderr, "rkcam: reload: encoder refused the new settings, keeping the old ones\n");
				set_rc(cfg, &c);
				mpi->control(ctx, MPP_ENC_SET_CFG, cfg);
			} else {
				fprintf(stderr, "rkcam: reload: %s %d kbit/s (max %d), gop %d\n",
					nc.rc == RC_VBR ? "vbr" : "cbr", nc.bitrate_kbps,
					nc.max_bitrate_kbps, nc.gop);
				c.rc = nc.rc;
				c.bitrate_kbps = nc.bitrate_kbps;
				c.max_bitrate_kbps = nc.max_bitrate_kbps;
				c.gop = nc.gop;
				c.stat_time = nc.stat_time;
				c.stats_interval = nc.stats_interval ? nc.stats_interval : c.stats_interval;
			}
			if (use_isp) {
				isp_apply(&nc.isp);
				c.isp = nc.isp;
			}
			alink_run_reload(&al, &c, &nc);
			memcpy(c.osd_pos, nc.osd_pos, sizeof c.osd_pos);	/* next OSD redraw */
			dvr_run_reload(&drun, &nc, orun.telem_fd >= 0);
		}
		dvr_run_poll(&drun, &orun, now_us());
		alink_run_poll(&al, &c, now_us() / 1000);
		preview_poll(&pv);
		if (preview_take_idr_request(&pv) | dvr_want_idr(dvr))
			mpi->control(ctx, MPP_ENC_SET_IDR_FRAME, NULL);
		struct pollfd p = { .fd = fd, .events = POLLIN };
		int r = poll(&p, 1, 2000);
		if (r == 0) {
			fprintf(stderr, "rkcam: no frame for 2 s\n");
			/* 10 s without a frame: the ISP is stuck; exit 3 so the
			 * supervisor restarts the camera pipeline */
			if (++idle >= 5) { rc = 3; break; }
			continue;
		}
		if (r < 0)
			continue;
		idle = 0;

		struct v4l2_plane pl[1] = { 0 };
		struct v4l2_buffer b = { .type = fmt.type, .memory = V4L2_MEMORY_MMAP, .m.planes = pl, .length = 1 };
		if (xioctl(fd, VIDIOC_DQBUF, &b) < 0) {
			if (errno == EAGAIN)
				continue;
			perror("DQBUF");
			rc = 3;
			break;
		}
		double t_frame = b.timestamp.tv_sec * 1e3 + b.timestamp.tv_usec / 1e3;

		/* frame tap before the encoder gets the buffer (a copy of the
		 * scaled Y plane: ~0.2 ms at 640x360, frame_tap_fps times a second) */
		if (tap) {
			uint64_t t = now_us();
			if (t >= tap_next) {
				frametap_put(tap, ymap[b.index], stride,
					     (uint64_t)b.timestamp.tv_sec * 1000000u + (uint64_t)b.timestamp.tv_usec, t);
				tap_next = tap_next + tap_period > t ? tap_next + tap_period : t + tap_period;
			}
		}

		MppFrame frame;
		mpp_frame_init(&frame);
		mpp_frame_set_width(frame, w);
		mpp_frame_set_height(frame, h);
		mpp_frame_set_hor_stride(frame, stride);
		mpp_frame_set_ver_stride(frame, h);
		mpp_frame_set_fmt(frame, MPP_FMT_YUV420SP);
		mpp_frame_set_buffer(frame, mbuf[b.index]);
		mpp_frame_set_eos(frame, 0);
		osd_mpp_attach(osd, frame);
		if (mpi->encode_put_frame(ctx, frame)) {
			fprintf(stderr, "rkcam: encode_put_frame failed\n");
			mpp_frame_deinit(&frame);
			xioctl(fd, VIDIOC_QBUF, &b);
			continue;
		}
		mpp_frame_deinit(&frame);

		MppPacket pkt = NULL;
		if (mpi->encode_get_packet(ctx, &pkt) == MPP_OK && pkt) {
			/* the encoder is done with the input: back to the ISP */
			xioctl(fd, VIDIOC_QBUF, &b);
			size_t len = mpp_packet_get_length(pkt);
			uint32_t ts = (uint32_t)(n * 90000ULL / fps);
			const uint8_t *data = mpp_packet_get_pos(pkt);
			rtp_h265_send(&rtp, data, len, ts, 1);
			preview_push(&pv, data, len, 1);
			/* the capture time (CLOCK_MONOTONIC, as bblog's .sync expects) */
			dvr_push(dvr, data, len, (uint64_t)b.timestamp.tv_sec * 1000000u +
				 (uint64_t)b.timestamp.tv_usec, 1);
			mpp_packet_deinit(&pkt);
			bytes += len;
			if (len > max_frame)
				max_frame = len;
			frames++;
			if (!got_first) {
				got_first = 1;
				iq_first_frame();      /* the custom IQ got the video running */
			}
		} else {
			xioctl(fd, VIDIOC_QBUF, &b);
		}
		n++;

		osd_run_poll(&orun, now_us());
		txdrop_poll(&txd, c.dst_port, rtp.pkts_sent, now_us() / 1000);
		if (now_us() >= fc_next) {
			fc_status(&orun, now_us());
			fc_next = now_us() + 1000000;
		}
		if (osd && osd_run_due(&orun, now_us())) {
			osd_view_t v;
			char rec[16];
			dvr_run_rec_label(&drun, rec, sizeof rec);
			osd_run_view(&orun, &v, rec, (unsigned long)n, now_us(), w, h, c.osd_pos);
			char link[24];
			alink_run_osd(&al, &c, now_us() / 1000, link, sizeof link);
			v.alink = link;
			char lost[16];
			txdrop_osd(&txd, lost, sizeof lost);
			v.txdrop = lost;
			uint64_t d = osd_run_draw(osd, &v, now_us);
			if (d > osd_worst) {
				osd_worst = d;
				fprintf(stderr, "osd: redraw took %llu us - slowest so far\n",
					(unsigned long long)d);
			}
			osd_run_done(&orun, now_us());
		}

		double l = now_ms() - t_frame;
		lat_sum += l;
		if (l > lat_max)
			lat_max = l;
		double t = now_ms(), s = (t - t0) / 1000;
		if (c.stats_interval && s >= c.stats_interval) {
			char ae[64] = "";
			float ems, egain;
			if (use_isp && !isp_exposure(&ems, &egain))
				snprintf(ae, sizeof ae, " | exp %.1f ms gain %.1fx", ems, egain);
			char ds[300];
			dvr_run_state(&drun, ds, sizeof ds);
			fprintf(stderr, "stats: %.1f fps, %.0f kbps, max frame %llu B, %.0f pkt/s, "
				"send errors %llu | latency avg %.1f max %.1f ms%s | preview %s | dvr %s\n",
				frames / s, bytes * 8 / s / 1000, (unsigned long long)max_frame,
				(rtp.pkts_sent - pkts0) / s, (unsigned long long)rtp.send_errors,
				frames ? lat_sum / frames : 0, lat_max, ae, pv.cfd >= 0 ? "on" : "off", ds);
			alink_run_stats(&al, &c, now_us() / 1000);
			t0 = t;
			frames = bytes = max_frame = 0;
			pkts0 = rtp.pkts_sent;
			lat_sum = lat_max = 0;
		}
	}

	if (dvr) {
		dvr_destroy(dvr);       /* finishes the current file */
		dvr_run_end(&drun);
	}
	alink_run_close(&al);
	preview_close(&pv);
	if (!got_first && stop && rc == 0)
		iq_stopped_early();
	xioctl(fd, VIDIOC_STREAMOFF, &type);
	for (unsigned i = 0; i < rb.count; i++)
		if (mbuf[i])
			mpp_buffer_put(mbuf[i]);
	osd_run_close(&orun);
	osd_destroy(osd);
	frametap_destroy(tap);
	for (unsigned i = 0; i < NBUF; i++)
		if (ymap[i])
			munmap(ymap[i], ymap_len[i]);
	mpp_enc_cfg_deinit(cfg);
	mpp_destroy(ctx);
	close(fd);
	if (use_isp)
		isp_stop();
	rtp_h265_close(&rtp);
	return rc;
}
