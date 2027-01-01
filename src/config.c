#include "config.h"
#include "serial.h"             /* blackbox_baud: the rates bblog can set */

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------- OSD layout */

const char *const osd_elem_name[OSD_N] = {
	"mode", "armed", "rec", "timer", "temp", "battery", "mah",
	"video", "uplink", "lq", "cross", "alink", "txdrop",
};

/* longest text of each element, in characters (keep in sync with the
 * configurator's OSD tab) */
const int osd_elem_chars[OSD_N] = {
	12,     /* GUIDED NOGPS: longest flight mode */
	8,      /* DISARMED */
	9,      /* CARD FULL */
	7,      /* T 00:00 */
	8,      /* CPU 100C */
	17,     /* 25.2V 123.4A 100% */
	9,      /* 12345 mAh */
	16,     /* 2304x1296 120fps */
	15,     /* UL -100dBm 100% */
	7,      /* LQ 100% */
	1,      /* crosshair */
	19,     /* MCS-- 12.5M TX FULL */
	9,      /* DROP 100% */
};

/* the layout before it could be moved (1280x720, 20 px font) */
const osd_pos_t osd_default_layout[OSD_N] = {
	{ 1, 25, 44 },   /* mode       top left */
	{ 1, 25, 81 },   /* armed      below it */
	{ 1, 457, 44 },  /* rec        top centre */
	{ 1, 908, 44 },  /* timer      top right */
	{ 1, 898, 81 },  /* temp       below it */
	{ 1, 25, 919 },  /* battery    bottom left */
	{ 1, 25, 883 },  /* mah        above it */
	{ 1, 833, 847 }, /* video      bottom right, 3rd line */
	{ 1, 833, 883 }, /* uplink     2nd line */
	{ 1, 908, 919 }, /* lq         bottom line */
	{ 1, 500, 500 }, /* cross      centre */
	{ 1, 25, 8 },    /* alink      top line, left (where OpenIPC has it) */
	{ 1, 215, 8 },   /* txdrop     next to it */
};

int osd_layout_parse(const char *s, osd_pos_t pos[OSD_N])
{
	osd_pos_t p[OSD_N];
	memcpy(p, osd_default_layout, sizeof p);
	while (*s) {
		char name[16];
		int on, x, y, n = 0;
		if (sscanf(s, "%15[a-z]:%d:%d:%d%n", name, &on, &x, &y, &n) != 4 || n == 0)
			return -1;
		if (on < 0 || on > 1 || x < 0 || x > 1000 || y < 0 || y > 1000)
			return -1;
		int i;
		for (i = 0; i < OSD_N && strcmp(name, osd_elem_name[i]); i++)
			;
		if (i < OSD_N) {        /* unknown names: from a newer version, skip */
			p[i].on = on;
			p[i].x = x;
			p[i].y = y;
		}
		s += n;
		if (*s == ',')
			s++;
		else if (*s)
			return -1;
	}
	memcpy(pos, p, sizeof p);
	return 0;
}

void config_defaults(rkfpv_config_t *c)
{
	memset(c, 0, sizeof(*c));
	c->width = 1280;
	c->height = 720;
	c->fps = 30;
	c->vi_chn = 0;
	snprintf(c->iq_dir, sizeof(c->iq_dir), "/oem/usr/share/iqfiles");

	c->rc = RC_CBR;
	c->bitrate_kbps = 3500;
	c->max_bitrate_kbps = 0;
	c->gop = GOP_AUTO;
	c->stat_time = 1;
	c->slice_bytes = 0;
	c->intra_refresh = 0;

	snprintf(c->dst_ip, sizeof(c->dst_ip), "127.0.0.1");
	c->dst_port = 5600;
	c->preview_port = 5602;
	c->pkt_size = 1400;
	/* majestic sends H.264 as 96 and H.265 as 97; PixelPilot and other
	 * OpenIPC ground stations pick the decoder from it */
	c->pt = 97;

	c->dvr = 0;             /* off: the 64 MB board has no RAM to spare */
	snprintf(c->dvr_dir, sizeof(c->dvr_dir), "/mnt/dvr");
	c->dvr_segment = 600;
	c->dvr_min_free = 300;
	c->dvr_overwrite = 1;
	c->dvr_ts = 0;
	c->dvr_buffer_kb = 1024;
	c->dvr_need_mount = 1;
	c->dvr_width = 0;       /* "link": record the radio stream, no 2nd encoder */
	c->dvr_height = 0;
	c->dvr_rc = RC_VBR;     /* quality where the scene needs it; the card has room */
	c->dvr_bitrate_kbps = 8000;
	c->dvr_gop = 30;        /* 1 s: fMP4 fragment and seek granularity */
	c->dvr_osd = 1;
	c->dvr_trigger = 0;
	c->dvr_arm_tail = 5;
	c->blackbox = 0;        /* bblog's keys: rkfpv only accepts them */
	c->blackbox_baud = 1500000;
	c->blackbox_osd = 1;

	/* iq = whatever the active IQ file sets (a custom IQ may set its own) */
	c->isp.brightness = c->isp.contrast = c->isp.saturation = c->isp.hue = ISP_IQ;
	c->isp.sharpness = ISP_IQ;
	c->isp.exp_max_ms = ISP_IQ;
	c->isp.gain_max = ISP_IQ;
	c->isp.antiflicker = ISP_IQ;
	c->isp.ae_delay = ISP_IQ;
	c->isp.ae_damp = ISP_IQ;
	/* bottom-weighted metering + highlight comp: widest usable range with the
	 * ground visible against a bright sky (AE metering DOE, 3 video modes) */
	c->isp.metering = METER_BOTTOM_STRONG;
	c->isp.blc = 0;
	c->isp.hlc = 50;
	c->isp.nr_spatial = 0;  /* off: no smearing on fast motion (user's choice) */
	c->isp.nr_temporal = 0;
	c->isp.dehaze = ISP_IQ;
	c->isp.wb = WB_AUTO;
	c->isp.ev = c->isp.ae_strategy = ISP_IQ;
	c->isp.drc = c->isp.gamma = ISP_IQ;

	c->osd = 1;             /* OSD on by default (release default) */
	c->osd_ext_port = 0;    /* other programs draw into the OSD (osd_ext.h) */
	c->osd_ext_ttl_ms = 500;
	c->frame_tap = 0;       /* small grey copy in shared memory (frametap.h) */
	c->frame_tap_fps = 10;
	c->frame_tap_scale = 2;
	memcpy(c->osd_pos, osd_default_layout, sizeof c->osd_pos);

	c->stats_interval = 5;

	c->alink_port = 5800;
	snprintf(c->alink_profiles, sizeof(c->alink_profiles), "/etc/txprofiles.conf");
	c->alink_max_bitrate = 0;
	c->alink_fallback_ms = 1000;
	c->alink_keyframe = 1;
	c->alink_signal = 0;
	c->tx_backoff = 1;
	c->wfb_cmd_port = 8000;
}

static int parse_int(const char *v, int lo, int hi, int *out)
{
	char *end;
	long n = strtol(v, &end, 10);
	if (end == v || *end != '\0' || n < lo || n > hi)
		return -1;
	*out = (int)n;
	return 0;
}

static int parse_size(const char *v, int *w, int *h)
{
	int a, b;
	char x;
	if (sscanf(v, "%d%c%d", &a, &x, &b) != 3 || (x != 'x' && x != 'X'))
		return -1;
	if (a < 64 || a > 4096 || b < 64 || b > 4096 || (a & 1) || (b & 1))
		return -1;
	*w = a;
	*h = b;
	return 0;
}

/* "iq" -> ISP_IQ, "off" -> 0 where allowed, else a number in lo..hi */
static int parse_isp(const char *v, int lo, int hi, int allow_off, int *out)
{
	if (!strcmp(v, "iq")) { *out = ISP_IQ; return 0; }
	if (allow_off && !strcmp(v, "off")) { *out = 0; return 0; }
	return parse_int(v, lo, hi, out);
}

static const char *const WB_NAMES[] = {
	"auto", "daylight", "cloudy", "shade", "twilight", "fluorescent", "incandescent", NULL
};

/* index = METER_* value; [0] is "iq" (ISP_IQ) */
static const char *const METER_NAMES[] = { "iq", "average", "bottom", "bottom_strong", NULL };

/* index = AE_STRAT_* value; [0] is "iq" (ISP_IQ) */
static const char *const STRAT_NAMES[] = { "iq", "highlight", "lowlight", NULL };

#define ISP_KEY(name, field, lo, hi, off) \
	if (!strcmp(key, name)) return parse_isp(val, lo, hi, off, &c->isp.field)

#define INT_KEY(name, field, lo, hi) \
	if (!strcmp(key, name)) return parse_int(val, lo, hi, &c->field)

int config_set(rkfpv_config_t *c, const char *key, const char *val)
{
	if (!strcmp(key, "size"))
		return parse_size(val, &c->width, &c->height);
	if (!strcmp(key, "osd_layout")) {
		/* never fatal: a bad layout must not stop the video */
		if (osd_layout_parse(val, c->osd_pos))
			fprintf(stderr, "config: bad osd_layout, using the default layout\n");
		return 0;
	}
	if (!strcmp(key, "sensor")) {
		if (!strcmp(val, "auto")) { c->sensor_w = c->sensor_h = 0; return 0; }
		return parse_size(val, &c->sensor_w, &c->sensor_h);
	}
	if (!strcmp(key, "rc")) {
		if (!strcmp(val, "cbr")) { c->rc = RC_CBR; return 0; }
		if (!strcmp(val, "vbr")) { c->rc = RC_VBR; return 0; }
		return -1;
	}
	if (!strcmp(key, "dst")) {
		snprintf(c->dst_ip, sizeof(c->dst_ip), "%s", val);
		return 0;
	}
	if (!strcmp(key, "isp_wb")) {
		for (int i = 0; WB_NAMES[i]; i++)
			if (!strcmp(val, WB_NAMES[i])) { c->isp.wb = i; return 0; }
		return -1;
	}
	if (!strcmp(key, "isp_metering")) {
		for (int i = 0; METER_NAMES[i]; i++)
			if (!strcmp(val, METER_NAMES[i])) { c->isp.metering = i ? i : ISP_IQ; return 0; }
		return -1;
	}
	if (!strcmp(key, "isp_ae_strategy")) {
		for (int i = 0; STRAT_NAMES[i]; i++)
			if (!strcmp(val, STRAT_NAMES[i])) { c->isp.ae_strategy = i ? i : ISP_IQ; return 0; }
		return -1;
	}
	if (!strcmp(key, "isp_antiflicker")) {
		if (!strcmp(val, "50")) { c->isp.antiflicker = 50; return 0; }
		if (!strcmp(val, "60")) { c->isp.antiflicker = 60; return 0; }
		return parse_isp(val, 0, 0, 1, &c->isp.antiflicker);
	}
	ISP_KEY("isp_brightness", brightness, 0, 255, 0);
	ISP_KEY("isp_contrast", contrast, 0, 255, 0);
	ISP_KEY("isp_saturation", saturation, 0, 255, 0);
	ISP_KEY("isp_hue", hue, 0, 255, 0);
	ISP_KEY("isp_sharpness", sharpness, 0, 100, 0);
	ISP_KEY("isp_exp_max", exp_max_ms, 1, 33, 0);
	ISP_KEY("isp_gain_max", gain_max, 1, 512, 0);
	ISP_KEY("isp_ae_delay", ae_delay, 0, 4, 0);
	ISP_KEY("isp_ae_damp", ae_damp, 0, 100, 0);
	ISP_KEY("isp_blc", blc, 0, 100, 1);
	ISP_KEY("isp_hlc", hlc, 0, 100, 1);
	ISP_KEY("isp_nr_spatial", nr_spatial, 1, 100, 1);
	ISP_KEY("isp_nr_temporal", nr_temporal, 1, 100, 1);
	ISP_KEY("isp_dehaze", dehaze, 1, 100, 1);
	ISP_KEY("isp_ev", ev, -100, 100, 0);
	ISP_KEY("isp_drc", drc, 1, 100, 1);
	ISP_KEY("isp_gamma", gamma, 10, 50, 0);
	if (!strcmp(key, "dvr_size")) {
		if (!strcmp(val, "link")) { c->dvr_width = c->dvr_height = 0; return 0; }
		return parse_size(val, &c->dvr_width, &c->dvr_height);
	}
	if (!strcmp(key, "dvr_rc")) {
		if (!strcmp(val, "cbr")) { c->dvr_rc = RC_CBR; return 0; }
		if (!strcmp(val, "vbr")) { c->dvr_rc = RC_VBR; return 0; }
		return -1;
	}
	INT_KEY("dvr_usb", dvr_usb, 0, 1);
	INT_KEY("dvr_idle", dvr_idle, 0, 1);
	if (!strcmp(key, "dvr_trigger")) {
		if (!strcmp(val, "always")) { c->dvr_trigger = 0; return 0; }
		if (!strcmp(val, "arm")) { c->dvr_trigger = 1; return 0; }
		return -1;
	}
	if (!strcmp(key, "dvr_format")) {
		if (!strcmp(val, "mp4")) { c->dvr_ts = 0; return 0; }
		if (!strcmp(val, "ts")) { c->dvr_ts = 1; return 0; }
		return -1;
	}
	if (!strcmp(key, "dvr_dir")) {
		snprintf(c->dvr_dir, sizeof c->dvr_dir, "%s", val);
		return 0;
	}
	if (!strcmp(key, "alink_signal")) {
		if (!strcmp(val, "snr")) { c->alink_signal = 0; return 0; }
		if (!strcmp(val, "score")) { c->alink_signal = 1; return 0; }
		return -1;
	}
	if (!strcmp(key, "alink_profiles")) {
		snprintf(c->alink_profiles, sizeof(c->alink_profiles), "%s", val);
		return 0;
	}
	if (!strcmp(key, "iq_dir")) {
		snprintf(c->iq_dir, sizeof(c->iq_dir), "%s", val);
		return 0;
	}
	INT_KEY("fps", fps, 1, 120);
	INT_KEY("vi_chn", vi_chn, 0, 2);
	INT_KEY("mirror", mirror, 0, 1);
	INT_KEY("flip", flip, 0, 1);
	INT_KEY("bitrate", bitrate_kbps, 100, 50000);
	INT_KEY("max_bitrate", max_bitrate_kbps, 0, 50000);
	if (!strcmp(key, "gop") && !strcmp(val, "auto")) { c->gop = GOP_AUTO; return 0; }
	INT_KEY("gop", gop, 1, 65536);
	INT_KEY("stat_time", stat_time, 1, 60);
	INT_KEY("slice_bytes", slice_bytes, 0, 1 << 20);
	INT_KEY("intra_refresh", intra_refresh, 0, 64);
	INT_KEY("port", dst_port, 1, 65535);
	INT_KEY("pkt_size", pkt_size, 200, 4000);
	INT_KEY("pt", pt, 96, 127);
	INT_KEY("preview_port", preview_port, 0, 65535);
	INT_KEY("stats", stats_interval, 0, 3600);
	INT_KEY("dvr", dvr, 0, 1);
	INT_KEY("osd", osd, 0, 1);
	INT_KEY("osd_ext_port", osd_ext_port, 0, 65535);
	INT_KEY("osd_ext_ttl_ms", osd_ext_ttl_ms, 100, 10000);
	INT_KEY("frame_tap", frame_tap, 0, 1);
	INT_KEY("frame_tap_fps", frame_tap_fps, 1, 30);
	INT_KEY("frame_tap_scale", frame_tap_scale, 1, 4);
	INT_KEY("dvr_segment", dvr_segment, 10, 3600);
	INT_KEY("dvr_min_free", dvr_min_free, 10, 1000000);
	INT_KEY("dvr_overwrite", dvr_overwrite, 0, 1);
	INT_KEY("dvr_buffer_kb", dvr_buffer_kb, 256, 16384);
	INT_KEY("dvr_need_mount", dvr_need_mount, 0, 1);
	INT_KEY("dvr_bitrate", dvr_bitrate_kbps, 500, 50000);
	INT_KEY("dvr_gop", dvr_gop, 1, 600);
	INT_KEY("dvr_osd", dvr_osd, 0, 1);
	INT_KEY("dvr_arm_tail", dvr_arm_tail, 0, 60);
	INT_KEY("blackbox", blackbox, 0, 1);
	if (!strcmp(key, "blackbox_baud")) {
		int b;
		if (parse_int(val, 115200, 2000000, &b) || !serial_baud(b))
			return -1;
		c->blackbox_baud = b;
		return 0;
	}
	INT_KEY("blackbox_osd", blackbox_osd, 0, 1);
	/* fpv / S99fpv's key (video memory pool at boot): rkfpv only accepts it */
	if (!strcmp(key, "mem_pool"))
		return strcmp(val, "auto") && strcmp(val, "24") ? -1 : 0;
	/* fpv-air's key on the Radxa ZERO 3W (device-tree overlay at boot) */
	if (!strcmp(key, "camera"))
		return strcmp(val, "imx462") && strcmp(val, "imx290") &&
			strcmp(val, "ov9281") ? -1 : 0;
	INT_KEY("alink_port", alink_port, 0, 65535);
	INT_KEY("alink_max_bitrate", alink_max_bitrate, 0, 50000);
	INT_KEY("alink_fallback_ms", alink_fallback_ms, 200, 10000);
	INT_KEY("alink_keyframe", alink_keyframe, 0, 1);
	INT_KEY("tx_backoff", tx_backoff, 0, 1);
	INT_KEY("wfb_cmd_port", wfb_cmd_port, 1, 65535);
	return -1;
}

static char *trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	char *e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = '\0';
	return s;
}

int config_load_file(rkfpv_config_t *c, const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) {
		/* never fatal: the video comes up with the defaults */
		fprintf(stderr, "config: WARNING: cannot read %s (%s), using the defaults\n",
			path, strerror(errno));
		return errno == ENOENT ? 0 : -1;
	}

	char line[512];         /* longer than any value fpv accepts (osd_layout: 400) */
	int lineno = 0, bad = 0;
	while (fgets(line, sizeof(line), f)) {
		lineno++;
		char *hash = strchr(line, '#');
		if (hash)
			*hash = '\0';
		char *s = trim(line);
		if (!*s)
			continue;
		char *eq = strchr(s, '=');
		if (!eq) {
			fprintf(stderr, "config: %s:%d: expected key=value, line ignored\n", path, lineno);
			bad++;
			continue;
		}
		*eq = '\0';
		char *k = trim(s), *v = trim(eq + 1);
		if (config_set(c, k, v)) {
			fprintf(stderr, "config: %s:%d: bad setting '%s=%s' ignored, keeping the default\n",
				path, lineno, k, v);
			bad++;
		}
	}
	fclose(f);
	return bad;
}

int config_gop(const rkfpv_config_t *c)
{
	int most = c->fps / 2 > 0 ? c->fps / 2 : 1;
	return c->gop == GOP_AUTO || c->gop > most ? most : c->gop;
}

/* The sensor modes (SC3336: 2304x1296 up to 30 fps, binned 1152x648 up to
 * 60 fps; "auto" = the full mode). A combination the sensor cannot deliver
 * would stop the pipeline at start: fall back to a mode that always works. */
int config_check(rkfpv_config_t *c)
{
	int sw = c->sensor_w ? c->sensor_w : SENSOR_FULL_W;
	int sh = c->sensor_h ? c->sensor_h : SENSOR_FULL_H;
	int binned = c->sensor_w == SENSOR_BIN_W && c->sensor_h == SENSOR_BIN_H;
	const char *why = NULL;
	if (c->width > sw || c->height > sh)
		why = "size is larger than the sensor mode";
	else if (binned && (c->width != SENSOR_BIN_W || c->height != SENSOR_BIN_H))
		why = "sensor 1152x648 needs size 1152x648";
	else if (c->fps > SENSOR_FULL_FPS && !binned)
		why = "more than 30 fps needs sensor 1152x648";
	else if (c->fps > SENSOR_BIN_FPS)
		why = "the sensor has no mode faster than 60 fps";
	int fixes = 0;
	if (why) {
		fprintf(stderr, "config: WARNING: size %dx%d fps %d sensor %s%dx%d: %s; "
			"using size 1280x720 fps 30 sensor auto\n", c->width, c->height, c->fps,
			c->sensor_w ? "" : "auto=", sw, sh, why);
		c->width = 1280;
		c->height = 720;
		c->fps = 30;
		c->sensor_w = c->sensor_h = 0;
		sw = SENSOR_FULL_W;
		sh = SENSOR_FULL_H;
		fixes++;
	}
	if (c->dvr_width && (c->dvr_width > sw || c->dvr_height > sh)) {
		fprintf(stderr, "config: WARNING: dvr_size %dx%d is larger than the sensor mode %dx%d; "
			"recording the link stream\n", c->dvr_width, c->dvr_height, sw, sh);
		c->dvr_width = c->dvr_height = 0;
		fixes++;
	}
	/* last: it follows the fps, which may have changed above */
	int gop = config_gop(c);
	if (c->gop != GOP_AUTO && c->gop != gop)
		fprintf(stderr, "config: gop %d is less than 2 keyframes a second at %d fps; using %d\n",
			c->gop, c->fps, gop);
	c->gop = gop;
	return fixes;
}

void config_print(const rkfpv_config_t *c)
{
	fprintf(stderr,
		"rkfpv: %dx%d@%d sensor=%dx%d vi_chn=%d iq=%s mirror=%d flip=%d\n"
		"rkfpv: h265 %s %d kbps (max %d) gop=%d stat=%ds slice=%d ir=%d\n"
		"rkfpv: rtp -> %s:%d pkt_size=%d pt=%d preview=%d\n"
		"rkfpv: dvr=%d %s segment=%ds min_free=%dMB overwrite=%d %s buffer=%dKB trigger=%s tail=%ds\n"
		"rkfpv: dvr stream %s %dx%d %s %d kbps gop=%d\n",
		c->width, c->height, c->fps, c->sensor_w, c->sensor_h, c->vi_chn,
		c->iq_dir[0] ? c->iq_dir : "(none)", c->mirror, c->flip,
		c->rc == RC_CBR ? "cbr" : "vbr", c->bitrate_kbps,
		c->max_bitrate_kbps, c->gop, c->stat_time, c->slice_bytes,
		c->intra_refresh, c->dst_ip, c->dst_port, c->pkt_size, c->pt, c->preview_port,
		c->dvr, c->dvr_dir, c->dvr_segment, c->dvr_min_free, c->dvr_overwrite,
		c->dvr_ts ? "ts" : "mp4", c->dvr_buffer_kb, c->dvr_trigger ? "arm" : "always", c->dvr_arm_tail,
		c->dvr_width ? "own" : "= link", c->dvr_width, c->dvr_height,
		c->dvr_rc == RC_CBR ? "cbr" : "vbr", c->dvr_bitrate_kbps, c->dvr_gop);
}
