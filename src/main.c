/*
 * rkfpv: camera -> AIQ -> VI -> VENC(H.265) -> RTP/UDP, for wfb-ng.
 *
 * Feed wfb_tx with "-u <port>" (UDP input) instead of majestic's
 * "-U rtp_local".
 *
 *   rkfpv [-c /etc/rkfpv.conf] [-s key=value]...
 *
 * SIGHUP re-reads the config file and applies bitrate / max_bitrate / gop /
 * rc / stat_time / alink_* live. Other keys need a restart.
 *
 * Adaptive link: the ground station's link score arrives on alink_port
 * (see alink.h); rkfpv sets bitrate itself and MCS / FEC through wfb_tx's
 * command port.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <getopt.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "rk_comm_venc.h"
#include "rk_mpi_mb.h"
#include "rk_mpi_sys.h"
#include "rk_mpi_venc.h"
#include "rk_mpi_vi.h"

#include "alink.h"
#include "config.h"
#include "isp.h"
#include "rtp_h265.h"

#define VENC_CHN 0
#define VI_DEV 0
#define VI_PIPE 0

static volatile sig_atomic_t g_quit;
static volatile sig_atomic_t g_reload;

/* Where the stream loop is, for the SIGSEGV report below. */
static volatile int g_stage;          /* 1 GetStream, 2 send, 3 Release */
static volatile unsigned long g_nframes, g_last_len, g_last_off, g_last_cnt;

static void put_ulong(char *b, int *n, const char *k, unsigned long v)
{
	char d[24];
	int i = 0;
	while (*k) b[(*n)++] = *k++;
	do { d[i++] = '0' + v % 10; v /= 10; } while (v);
	while (i) b[(*n)++] = d[--i];
}

/* async-signal-safe crash report: which loop stage, how many frames */
static void on_segv(int sig, siginfo_t *si, void *uc)
{
	char b[256];
	int n = 0;
	(void)uc;
	put_ulong(b, &n, "rkfpv: CRASH sig=", (unsigned long)sig);
	put_ulong(b, &n, " addr=", (unsigned long)si->si_addr);
	put_ulong(b, &n, " stage=", (unsigned long)g_stage);
	put_ulong(b, &n, " frames=", g_nframes);
	put_ulong(b, &n, " len=", g_last_len);
	put_ulong(b, &n, " off=", g_last_off);
	put_ulong(b, &n, " packs=", g_last_cnt);
	b[n++] = '\n';
	write(2, b, n);
	_exit(128 + sig);
}

static void on_signal(int sig)
{
	if (sig == SIGHUP)
		g_reload = 1;
	else
		g_quit = 1;
}

static uint64_t now_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* ---- VI ---------------------------------------------------------------- */

static int vi_dev_init(void)
{
	VI_DEV_ATTR_S dev;
	VI_DEV_BIND_PIPE_S bind;
	memset(&dev, 0, sizeof(dev));
	memset(&bind, 0, sizeof(bind));

	RK_S32 ret = RK_MPI_VI_GetDevAttr(VI_DEV, &dev);
	if (ret == RK_ERR_VI_NOT_CONFIG) {
		ret = RK_MPI_VI_SetDevAttr(VI_DEV, &dev);
		if (ret != RK_SUCCESS) {
			fprintf(stderr, "RK_MPI_VI_SetDevAttr: %#x\n", ret);
			return -1;
		}
	}
	if (RK_MPI_VI_GetDevIsEnable(VI_DEV) != RK_SUCCESS) {
		ret = RK_MPI_VI_EnableDev(VI_DEV);
		if (ret != RK_SUCCESS) {
			fprintf(stderr, "RK_MPI_VI_EnableDev: %#x\n", ret);
			return -1;
		}
		bind.u32Num = 1;
		bind.PipeId[0] = VI_PIPE;
		ret = RK_MPI_VI_SetDevBindPipe(VI_DEV, &bind);
		if (ret != RK_SUCCESS) {
			fprintf(stderr, "RK_MPI_VI_SetDevBindPipe: %#x\n", ret);
			return -1;
		}
	}
	return 0;
}

static int vi_chn_init(const rkfpv_config_t *c)
{
	VI_CHN_ATTR_S a;
	memset(&a, 0, sizeof(a));
	a.stIspOpt.u32BufCount = 2;
	a.stIspOpt.enMemoryType = VI_V4L2_MEMORY_TYPE_DMABUF;
	a.stSize.u32Width = c->width;
	a.stSize.u32Height = c->height;
	a.enPixelFormat = RK_FMT_YUV420SP;
	a.enCompressMode = COMPRESS_MODE_NONE;
	a.u32Depth = 0;            /* bound to VENC, we never pull frames */
	a.stFrameRate.s32SrcFrameRate = -1;
	a.stFrameRate.s32DstFrameRate = -1;

	RK_S32 ret = RK_MPI_VI_SetChnAttr(VI_PIPE, c->vi_chn, &a);
	if (ret == RK_SUCCESS)
		ret = RK_MPI_VI_EnableChn(VI_PIPE, c->vi_chn);
	if (ret != RK_SUCCESS) {
		fprintf(stderr, "VI channel %d: %#x\n", c->vi_chn, ret);
		return -1;
	}
	return 0;
}

/* ---- VENC -------------------------------------------------------------- */

static void fill_rc(VENC_RC_ATTR_S *rc, const rkfpv_config_t *c)
{
	memset(rc, 0, sizeof(*rc));
	if (c->rc == RC_VBR) {
		rc->enRcMode = VENC_RC_MODE_H265VBR;
		VENC_H265_VBR_S *v = &rc->stH265Vbr;
		v->u32Gop = c->gop;
		v->u32SrcFrameRateNum = c->fps;
		v->u32SrcFrameRateDen = 1;
		v->fr32DstFrameRateNum = c->fps;
		v->fr32DstFrameRateDen = 1;
		v->u32BitRate = c->bitrate_kbps;
		v->u32MaxBitRate = c->max_bitrate_kbps ? c->max_bitrate_kbps
						       : c->bitrate_kbps * 3 / 2;
		v->u32MinBitRate = c->bitrate_kbps / 2;
		v->u32StatTime = c->stat_time;
	} else {
		rc->enRcMode = VENC_RC_MODE_H265CBR;
		VENC_H265_CBR_S *v = &rc->stH265Cbr;
		v->u32Gop = c->gop;
		v->u32SrcFrameRateNum = c->fps;
		v->u32SrcFrameRateDen = 1;
		v->fr32DstFrameRateNum = c->fps;
		v->fr32DstFrameRateDen = 1;
		v->u32BitRate = c->bitrate_kbps;
		v->u32StatTime = c->stat_time;
	}
}

static int venc_init(const rkfpv_config_t *c)
{
	VENC_CHN_ATTR_S a;
	memset(&a, 0, sizeof(a));

	a.stVencAttr.enType = RK_VIDEO_ID_HEVC;
	a.stVencAttr.enPixelFormat = RK_FMT_YUV420SP;
	a.stVencAttr.u32Profile = H265E_PROFILE_MAIN;
	a.stVencAttr.u32PicWidth = c->width;
	a.stVencAttr.u32PicHeight = c->height;
	a.stVencAttr.u32VirWidth = c->width;
	a.stVencAttr.u32VirHeight = c->height;
	a.stVencAttr.u32StreamBufCnt = 2;
	a.stVencAttr.u32BufSize = c->width * c->height / 2;
	a.stVencAttr.enMirror = MIRROR_NONE;
	fill_rc(&a.stRcAttr, c);
	a.stGopAttr.enGopMode = VENC_GOPMODE_NORMALP;
	a.stGopAttr.u32MaxLtrCount = 0;

	RK_S32 ret = RK_MPI_VENC_CreateChn(VENC_CHN, &a);
	if (ret != RK_SUCCESS) {
		fprintf(stderr, "RK_MPI_VENC_CreateChn: %#x\n", ret);
		return -1;
	}

	if (c->slice_bytes > 0) {
		VENC_SLICE_SPLIT_S s;
		memset(&s, 0, sizeof(s));
		s.bSplitEnable = RK_TRUE;
		s.u32SplitMode = 0;               /* by byte count */
		s.u32SplitSize = c->slice_bytes;
		ret = RK_MPI_VENC_SetSliceSplit(VENC_CHN, &s);
		if (ret != RK_SUCCESS)
			fprintf(stderr, "warning: slice split: %#x\n", ret);
	}

	if (c->intra_refresh > 0) {
		VENC_INTRA_REFRESH_S ir;
		memset(&ir, 0, sizeof(ir));
		ir.bRefreshEnable = RK_TRUE;
		ir.enIntraRefreshMode = INTRA_REFRESH_ROW;
		ir.u32RefreshNum = c->intra_refresh;
		ir.u32ReqIQp = 30;
		ret = RK_MPI_VENC_SetIntraRefresh(VENC_CHN, &ir);
		if (ret != RK_SUCCESS)
			fprintf(stderr, "warning: intra refresh: %#x\n", ret);
	}

	VENC_RECV_PIC_PARAM_S r;
	memset(&r, 0, sizeof(r));
	r.s32RecvPicNum = -1;
	ret = RK_MPI_VENC_StartRecvFrame(VENC_CHN, &r);
	if (ret != RK_SUCCESS) {
		fprintf(stderr, "RK_MPI_VENC_StartRecvFrame: %#x\n", ret);
		return -1;
	}
	return 0;
}

/* Applies the rate-control part of a new config without restarting.
 * idr = 0: no keyframe (adaptive link: a big IDR on a weak link hurts). */
static int venc_set_rc(const rkfpv_config_t *c, int idr)
{
	VENC_CHN_ATTR_S a;
	if (RK_MPI_VENC_GetChnAttr(VENC_CHN, &a) != RK_SUCCESS)
		return -1;
	fill_rc(&a.stRcAttr, c);
	if (RK_MPI_VENC_SetChnAttr(VENC_CHN, &a) != RK_SUCCESS)
		return -1;
	if (idr)
		RK_MPI_VENC_RequestIDR(VENC_CHN, RK_TRUE);
	return 0;
}

static void venc_apply_rc(const rkfpv_config_t *c)
{
	if (venc_set_rc(c, 1)) {
		fprintf(stderr, "reload: rate control not applied\n");
		return;
	}
	fprintf(stderr, "reload: %s %d kbps gop=%d applied\n",
		c->rc == RC_CBR ? "cbr" : "vbr", c->bitrate_kbps, c->gop);
}

/* ---- adaptive link ----------------------------------------------------- */

/* wfb_tx -C command protocol (wfb-ng src/tx_cmd.h) */
#define WFB_CMD_SET_FEC   1
#define WFB_CMD_SET_RADIO 2
#define WFB_CMD_GET_RADIO 4

typedef struct {
	uint8_t stbc, ldpc, short_gi, bandwidth, mcs_index, vht_mode, vht_nss;
} __attribute__((packed)) wfb_radio_t;

typedef struct {
	uint32_t req_id;
	uint8_t cmd_id;
	union {
		struct { uint8_t k, n; } __attribute__((packed)) fec;
		wfb_radio_t radio;
	} __attribute__((packed)) u;
} __attribute__((packed)) wfb_req_t;

typedef struct {
	uint32_t req_id;
	uint32_t rc;
	wfb_radio_t radio;
} __attribute__((packed)) wfb_resp_t;

typedef struct {
	int sock;               /* wfb_rx -p 160 -> tunnel batches */
	int cmd;                /* -> wfb_tx -C */
	alink_t a;
	int kbps;               /* bitrate alink set, 0 = config's */
	int fec_k, fec_n;       /* FEC alink set, 0 = unknown */
	int mcs, short_gi;      /* radio alink set, -1 = unknown */
	uint32_t req_id;
} alink_rt_t;

/* one request / reply with wfb_tx; returns wfb_tx's rc, -1 no reply */
static int wfb_cmd(alink_rt_t *r, wfb_req_t *q, size_t qlen, wfb_resp_t *resp)
{
	char junk[64];
	while (recv(r->cmd, junk, sizeof(junk), MSG_DONTWAIT) >= 0)
		;               /* late replies to earlier requests */
	q->req_id = htonl(++r->req_id);
	if (send(r->cmd, q, qlen, 0) != (ssize_t)qlen)
		return -1;
	for (;;) {          /* SO_RCVTIMEO bounds each wait */
		ssize_t n = recv(r->cmd, resp, sizeof(*resp), 0);
		if (n < 8)
			return -1;
		if (resp->req_id == q->req_id)
			return (int)ntohl(resp->rc);
	}
}

static int profiles_load(const rkfpv_config_t *c, alink_profile_t *p)
{
	char err[160], warn[512];
	int n = alink_load_profiles(c->alink_profiles, p, ALINK_MAX_PROFILES,
				    err, sizeof(err), warn, sizeof(warn));
	if (n < 0)
		fprintf(stderr, "alink: %s: %s, adaptive link off\n", c->alink_profiles, err);
	else if (warn[0])
		fprintf(stderr, "alink: capped: %s\n", warn);
	return n;
}

static int alink_open(alink_rt_t *r, const rkfpv_config_t *c)
{
	alink_profile_t p[ALINK_MAX_PROFILES];
	memset(r, 0, sizeof(*r));
	r->sock = r->cmd = -1;
	r->mcs = -1;
	if (!c->alink_port)
		return -1;
	int n = profiles_load(c, p);
	if (n < 0)
		return -1;
	alink_init(&r->a, p, n, c->alink_fallback_ms, c->alink_keyframe);

	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sa.sin_port = htons(c->alink_port);
	r->sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (r->sock < 0 || bind(r->sock, (struct sockaddr *)&sa, sizeof(sa))) {
		fprintf(stderr, "alink: udp %d: %s, adaptive link off\n", c->alink_port, strerror(errno));
		goto fail;
	}
	fcntl(r->sock, F_SETFL, O_NONBLOCK);

	sa.sin_port = htons(c->wfb_cmd_port);
	struct timeval tv = { 0, 100000 };
	r->cmd = socket(AF_INET, SOCK_DGRAM, 0);
	if (r->cmd < 0 || connect(r->cmd, (struct sockaddr *)&sa, sizeof(sa)) ||
	    setsockopt(r->cmd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv))) {
		fprintf(stderr, "alink: wfb_tx command socket: %s\n", strerror(errno));
		goto fail;
	}
	fprintf(stderr, "alink: %d profiles from %s, listening on udp %d\n",
		n, c->alink_profiles, c->alink_port);
	return 0;
fail:
	if (r->sock >= 0) close(r->sock);
	if (r->cmd >= 0) close(r->cmd);
	r->sock = r->cmd = -1;
	return -1;
}

static void alink_set_kbps(alink_rt_t *r, const rkfpv_config_t *c, int kbps)
{
	if (kbps == (r->kbps ? r->kbps : c->bitrate_kbps)) {
		r->kbps = kbps;
		return;
	}
	rkfpv_config_t n = *c;
	n.bitrate_kbps = kbps;
	n.max_bitrate_kbps = 0;          /* VBR peak scales with it */
	if (venc_set_rc(&n, 0) == 0)
		r->kbps = kbps;
	else
		fprintf(stderr, "alink: bitrate %d failed\n", kbps);
}

static void alink_set_fec(alink_rt_t *r, int k, int n)
{
	if (k == r->fec_k && n == r->fec_n)
		return;
	wfb_req_t q = { .cmd_id = WFB_CMD_SET_FEC, .u.fec = { (uint8_t)k, (uint8_t)n } };
	wfb_resp_t resp;
	int rc = wfb_cmd(r, &q, offsetof(wfb_req_t, u) + sizeof(q.u.fec), &resp);
	if (rc == 0) {
		r->fec_k = k;
		r->fec_n = n;
	} else {
		r->fec_k = 0;
		fprintf(stderr, "alink: set FEC %d/%d: %s\n", k, n, rc < 0 ? "no reply from wfb_tx" : strerror(rc));
	}
}

static void alink_set_radio(alink_rt_t *r, int mcs, int short_gi)
{
	if (mcs == r->mcs && short_gi == r->short_gi)
		return;
	/* keep stbc / ldpc / bandwidth as wfb.sh started wfb_tx */
	wfb_req_t q = { .cmd_id = WFB_CMD_GET_RADIO };
	wfb_resp_t resp;
	int rc = wfb_cmd(r, &q, offsetof(wfb_req_t, u), &resp);
	if (rc == 0) {
		q.cmd_id = WFB_CMD_SET_RADIO;
		q.u.radio = resp.radio;
		q.u.radio.mcs_index = (uint8_t)mcs;
		q.u.radio.short_gi = (uint8_t)short_gi;
		rc = wfb_cmd(r, &q, offsetof(wfb_req_t, u) + sizeof(q.u.radio), &resp);
	}
	if (rc == 0) {
		r->mcs = mcs;
		r->short_gi = short_gi;
	} else {
		r->mcs = -1;
		fprintf(stderr, "alink: set MCS %d: %s\n", mcs, rc < 0 ? "no reply from wfb_tx" : strerror(rc));
	}
}

static void alink_act(alink_rt_t *r, const rkfpv_config_t *c, const alink_action_t *act)
{
	if (act->keyframe) {
		RK_MPI_VENC_RequestIDR(VENC_CHN, RK_TRUE);
		fprintf(stderr, "alink: keyframe requested by the ground station\n");
	}
	if (!act->change)
		return;
	const alink_profile_t *p = &r->a.prof[act->to];
	int cap = c->alink_max_bitrate ? c->alink_max_bitrate : c->bitrate_kbps;
	int kbps = p->bitrate < cap ? p->bitrate : cap;
	/* the bitrate never exceeds what the link carries in between: lower it
	 * before slowing the radio, raise it after speeding the radio up */
	int down = kbps < (r->kbps ? r->kbps : c->bitrate_kbps);
	if (down)
		alink_set_kbps(r, c, kbps);
	alink_set_fec(r, p->fec_k, p->fec_n);
	alink_set_radio(r, p->mcs, p->short_gi);
	if (!down)
		alink_set_kbps(r, c, kbps);
	fprintf(stderr, "alink: score %d -> %d-%d: mcs %d %s gi, fec %d/%d, %d kbps%s\n",
		r->a.last_score, p->lo, p->hi, p->mcs, p->short_gi ? "short" : "long",
		p->fec_k, p->fec_n, kbps, p->lo <= 999 ? " (no reports from the ground: fallback)" : "");
}

static void alink_poll(alink_rt_t *r, const rkfpv_config_t *c)
{
	uint8_t buf[4096];
	alink_action_t act;
	uint64_t now = now_us() / 1000;
	ssize_t n;
	while ((n = recv(r->sock, buf, sizeof(buf), MSG_DONTWAIT)) >= 0) {
		const uint8_t *pl;
		size_t pll, off = 0;
		alink_msg_t m;
		int k;
		if (alink_framed(buf, (size_t)n)) {     /* sent straight to alink_port */
			if (alink_parse(buf, (size_t)n, &m) == 0) {
				alink_on_msg(&r->a, &m, now, &act);
				alink_act(r, c, &act);
			}
			continue;
		}
		/* a wfb_tun batch; empty datagrams are the tunnel's keepalive */
		while ((k = alink_tun_next(buf, (size_t)n, &off, ALINK_PORT, &pl, &pll)) == 1)
			if (alink_parse(pl, pll, &m) == 0) {
				alink_on_msg(&r->a, &m, now, &act);
				alink_act(r, c, &act);
			}
		/* not a batch either: unframed text (a test sender) */
		if (k < 0 && off == 0 && alink_parse(buf, (size_t)n, &m) == 0) {
			alink_on_msg(&r->a, &m, now, &act);
			alink_act(r, c, &act);
		}
	}
	alink_tick(&r->a, now, &act);
	alink_act(r, c, &act);
}

/* ---- main -------------------------------------------------------------- */

static void usage(const char *p)
{
	fprintf(stderr,
		"usage: %s [-c config] [-s key=value]...\n"
		"keys: size fps vi_chn iq_dir mirror flip rc(cbr|vbr) bitrate max_bitrate\n"
		"      gop stat_time slice_bytes intra_refresh dst port pkt_size stats\n"
		"defaults: size=1280x720 fps=30 rc=cbr bitrate=3500 gop=30 dst=127.0.0.1\n"
		"          port=5600 pkt_size=1400\n", p);
}

#define MAX_OVERRIDES 32

static int load_config(rkfpv_config_t *c, const char *path,
		       char **ov, int nov)
{
	config_defaults(c);
	int rc = config_load_file(c, path);
	for (int i = 0; i < nov; i++) {
		char buf[256];
		snprintf(buf, sizeof(buf), "%s", ov[i]);
		char *eq = strchr(buf, '=');
		if (!eq || (*eq = '\0', config_set(c, buf, eq + 1))) {
			fprintf(stderr, "bad -s '%s'\n", ov[i]);
			rc = -1;
		}
	}
	return rc;
}

int main(int argc, char **argv)
{
	const char *cfg_path = "/etc/rkfpv.conf";
	char *ov[MAX_OVERRIDES];
	int nov = 0, opt;

	while ((opt = getopt(argc, argv, "c:s:h")) != -1) {
		switch (opt) {
		case 'c': cfg_path = optarg; break;
		case 's':
			if (nov < MAX_OVERRIDES)
				ov[nov++] = optarg;
			break;
		default: usage(argv[0]); return opt == 'h' ? 0 : 1;
		}
	}

	rkfpv_config_t cfg;
	if (load_config(&cfg, cfg_path, ov, nov))
		return 1;
	config_print(&cfg);

	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	struct sigaction sv;
	memset(&sv, 0, sizeof(sv));
	sv.sa_sigaction = on_segv;
	sv.sa_flags = SA_SIGINFO | SA_RESETHAND;
	sigaction(SIGSEGV, &sv, NULL);
	sigaction(SIGBUS, &sv, NULL);

	rtp_h265_t rtp;
	if (rtp_h265_open(&rtp, cfg.dst_ip, cfg.dst_port, cfg.pkt_size)) {
		fprintf(stderr, "cannot open UDP socket to %s:%d\n", cfg.dst_ip, cfg.dst_port);
		return 1;
	}
	rtp.pt = (uint8_t)cfg.pt;

	int ret = 1, isp_up = 0, vi_up = 0, venc_up = 0, bound = 0;
	MPP_CHN_S src = { .enModId = RK_ID_VI, .s32DevId = VI_DEV, .s32ChnId = cfg.vi_chn };
	MPP_CHN_S dst = { .enModId = RK_ID_VENC, .s32DevId = 0, .s32ChnId = VENC_CHN };

	if (cfg.iq_dir[0]) {
		if (isp_start(cfg.iq_dir, cfg.fps, cfg.mirror, cfg.flip))
			goto out;
		isp_up = 1;
	} else {
		fprintf(stderr, "warning: iq_dir empty, AIQ not started (colors will be off)\n");
	}

	if (RK_MPI_SYS_Init() != RK_SUCCESS) {
		fprintf(stderr, "RK_MPI_SYS_Init failed\n");
		goto out;
	}
	if (vi_dev_init() || vi_chn_init(&cfg))
		goto out;
	vi_up = 1;
	if (venc_init(&cfg))
		goto out;
	venc_up = 1;
	if (RK_MPI_SYS_Bind(&src, &dst) != RK_SUCCESS) {
		fprintf(stderr, "bind VI -> VENC failed\n");
		goto out;
	}
	bound = 1;

	alink_rt_t al;
	int al_on = alink_open(&al, &cfg) == 0;

	VENC_STREAM_S st;
	memset(&st, 0, sizeof(st));
	/* room for several packs even though rockit hands out one per frame */
#define MAX_PACKS 8
	st.pstPack = calloc(MAX_PACKS, sizeof(VENC_PACK_S));
	if (!st.pstPack)
		goto out;

	uint64_t t0 = now_us(), frames = 0, bytes = 0, max_frame = 0, cur_frame = 0;
	uint64_t pkts0 = 0, t_start = t0;
	int got_first = 0;
	fprintf(stderr, "rkfpv: pipeline up, waiting for frames\n");

	while (!g_quit) {
		if (g_reload) {
			g_reload = 0;
			rkfpv_config_t n;
			if (load_config(&n, cfg_path, ov, nov) == 0) {
				if (n.width != cfg.width || n.height != cfg.height ||
				    n.fps != cfg.fps || n.dst_port != cfg.dst_port ||
				    strcmp(n.dst_ip, cfg.dst_ip) || n.pkt_size != cfg.pkt_size)
					fprintf(stderr, "reload: size/fps/dst/pkt_size need a restart\n");
				venc_apply_rc(&n);
				cfg.rc = n.rc;
				cfg.bitrate_kbps = n.bitrate_kbps;
				cfg.max_bitrate_kbps = n.max_bitrate_kbps;
				cfg.gop = n.gop;
				cfg.stat_time = n.stat_time;
				cfg.alink_max_bitrate = n.alink_max_bitrate;
				cfg.alink_fallback_ms = n.alink_fallback_ms;
				cfg.alink_keyframe = n.alink_keyframe;
				snprintf(cfg.alink_profiles, sizeof(cfg.alink_profiles), "%s", n.alink_profiles);
				if (al_on) {
					/* the encoder is back at the config's bitrate;
					 * alink applies its profile again on the next report */
					alink_profile_t p[ALINK_MAX_PROFILES];
					int np = profiles_load(&cfg, p);
					if (np > 0)
						alink_reconfigure(&al.a, p, np, cfg.alink_fallback_ms, cfg.alink_keyframe);
					else
						alink_reconfigure(&al.a, al.a.prof, al.a.nprof, cfg.alink_fallback_ms, cfg.alink_keyframe);
					al.kbps = 0;
					al.fec_k = 0;
					al.mcs = -1;
				}
			}
		}
		if (al_on)
			alink_poll(&al, &cfg);

		g_stage = 1;
		RK_S32 r = RK_MPI_VENC_GetStream(VENC_CHN, &st, 200);
		if (r != RK_SUCCESS)
			continue;   /* timeout or transient error; signals land here too */

		RK_U32 npack = st.u32PackCount;
		if (npack > MAX_PACKS) {
			fprintf(stderr, "rkfpv: %u packs in one frame, using %d\n", npack, MAX_PACKS);
			npack = MAX_PACKS;
		}
		g_last_cnt = st.u32PackCount;
		g_stage = 2;
		for (RK_U32 i = 0; i < npack; i++) {
			VENC_PACK_S *p = &st.pstPack[i];
			/* As the Rockchip samples and rkipc read it: the MB's virtual
			 * address is the start of the stream, u32Len its length.
			 * u32Offset is not used there and is not reliable. */
			uint8_t *data = (uint8_t *)RK_MPI_MB_Handle2VirAddr(p->pMbBlk);
			size_t len = p->u32Len;
			uint32_t ts = (uint32_t)(p->u64PTS * 9 / 100);   /* us -> 90 kHz */

			g_last_len = len;
			g_last_off = p->u32Offset;
			if (!data || len == 0 || len > (size_t)cfg.width * cfg.height * 2) {
				fprintf(stderr, "rkfpv: bad pack %u: data=%p len=%zu off=%u, skipped\n",
					i, (void *)data, len, p->u32Offset);
				continue;
			}

			rtp_h265_send(&rtp, data, len, ts, p->bFrameEnd);

			bytes += len;
			cur_frame += len;
			if (p->bFrameEnd) {
				frames++;
				g_nframes++;
				if (cur_frame > max_frame)
					max_frame = cur_frame;
				cur_frame = 0;
			}
		}
		g_stage = 3;
		RK_MPI_VENC_ReleaseStream(VENC_CHN, &st);

		if (!got_first) {
			got_first = 1;
			fprintf(stderr, "rkfpv: first frame after %llu ms (%llu B)\n",
				(unsigned long long)((now_us() - t_start) / 1000),
				(unsigned long long)bytes);
		}

		uint64_t t = now_us();
		if (cfg.stats_interval && t - t0 >= (uint64_t)cfg.stats_interval * 1000000u) {
			double s = (t - t0) / 1e6;
			fprintf(stderr, "stats: %.1f fps, %.0f kbps, max frame %llu B, "
				"%.0f pkt/s, send errors %llu\n",
				frames / s, bytes * 8 / s / 1000, (unsigned long long)max_frame,
				(rtp.pkts_sent - pkts0) / s,
				(unsigned long long)rtp.send_errors);
			if (al_on && al.a.have_msg && al.a.cur >= 0)
				fprintf(stderr, "alink: score %d, %d-%d, mcs %d, %d kbps, %lu reports, last %llu ms ago\n",
					al.a.last_score, al.a.prof[al.a.cur].lo, al.a.prof[al.a.cur].hi,
					al.mcs, al.kbps ? al.kbps : cfg.bitrate_kbps, al.a.msgs,
					(unsigned long long)(t / 1000 - al.a.last_msg_ms));
			t0 = t;
			frames = bytes = max_frame = 0;
			pkts0 = rtp.pkts_sent;
		}
	}
	free(st.pstPack);
	if (al_on) {
		close(al.sock);
		close(al.cmd);
	}
	ret = 0;
	fprintf(stderr, "rkfpv: stopping (%s)\n", g_quit ? "signal" : "error");

out:
	/* each step is logged so a crash during teardown shows where it was */
	if (bound) {
		fprintf(stderr, "rkfpv: unbind\n");
		RK_MPI_SYS_UnBind(&src, &dst);
	}
	if (vi_up) {
		fprintf(stderr, "rkfpv: vi chn off\n");
		RK_MPI_VI_DisableChn(VI_PIPE, cfg.vi_chn);
	}
	if (venc_up) {
		fprintf(stderr, "rkfpv: venc off\n");
		RK_MPI_VENC_StopRecvFrame(VENC_CHN);
		RK_MPI_VENC_DestroyChn(VENC_CHN);
	}
	if (vi_up) {
		fprintf(stderr, "rkfpv: vi dev off\n");
		RK_MPI_VI_DisableDev(VI_DEV);
	}
	if (isp_up) {
		fprintf(stderr, "rkfpv: isp stop\n");
		isp_stop();
	}
	fprintf(stderr, "rkfpv: sys exit\n");
	RK_MPI_SYS_Exit();
	rtp_h265_close(&rtp);
	fprintf(stderr, "rkfpv: done\n");
	return ret;
}
