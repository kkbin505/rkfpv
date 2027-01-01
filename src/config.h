#ifndef RKFPV_CONFIG_H
#define RKFPV_CONFIG_H

#include <stddef.h>

typedef enum { RC_CBR = 0, RC_VBR = 1 } rc_mode_t;

/* ISP (rkaiq) runtime controls. ISP_IQ = keep the IQ file's value. */
#define ISP_IQ (-1000)   /* outside every range, incl. negative isp_ev */
enum { WB_AUTO = 0, WB_DAYLIGHT, WB_CLOUDY, WB_SHADE, WB_TWILIGHT, WB_FLUORESCENT, WB_INCANDESCENT };
/* AE metering grid; ISP_IQ = the IQ file's grid (SC3336: center-weighted) */
enum { METER_AVERAGE = 1, METER_BOTTOM, METER_BOTTOM_STRONG };
/* AE strategy; ISP_IQ = the IQ file's (SC3336: lowlight) */
enum { AE_STRAT_HIGHLIGHT = 1, AE_STRAT_LOWLIGHT };

typedef struct {
	int brightness, contrast, saturation, hue;  /* iq | 0..255 (128 = neutral) */
	int sharpness;          /* iq | 0..100 */
	int exp_max_ms;         /* iq | 1..33 ms: longest exposure (motion blur) */
	int gain_max;           /* iq | 1..512 x */
	int antiflicker;        /* iq | 0 off | 50 | 60 */
	int ae_delay;           /* iq | 0..4 frames before AE reacts */
	int ae_damp;            /* iq | 0..100 = AE damping 0.00..1.00 */
	int metering;           /* iq | METER_*: which part of the picture AE exposes for */
	int blc, hlc;           /* 0 off | 1..100: backlight / highlight compensation */
	int nr_spatial;         /* iq | 0 off | 1..100 */
	int nr_temporal;        /* iq | 0 off | 1..100 */
	int dehaze;             /* iq | 0 off | 1..100 */
	int wb;                 /* WB_* */
	int ev;                 /* iq | -100..100: AE target bias, % (negative = darker) */
	int ae_strategy;        /* iq | AE_STRAT_*: protect highlights or shadows */
	int drc;                /* iq | 0 off | 1..100: local tone mapping strength */
	int gamma;              /* iq | 10..50: gamma x0.1 (22 = 2.2, higher = brighter shadows) */
} isp_settings_t;

/* OSD elements, in the order of their names in osd_layout (config.c) */
enum { OSD_MODE, OSD_ARMED, OSD_REC, OSD_TIMER, OSD_TEMP, OSD_BATTERY, OSD_MAH,
       OSD_VIDEO, OSD_UPLINK, OSD_LQ, OSD_CROSS, OSD_ALINK, OSD_TXDROP, OSD_N };

/* Where one element goes. x, y: top-left corner of the element's box in
 * 1/1000 of the picture (the crosshair: its centre). The box is as wide as
 * the element's longest text (osd_elem_chars); the text is left-aligned,
 * centred or right-aligned in it when the box is in the left, middle or
 * right third of the picture. */
typedef struct { int on, x, y; } osd_pos_t;

extern const char *const osd_elem_name[OSD_N];
extern const int osd_elem_chars[OSD_N];
extern const osd_pos_t osd_default_layout[OSD_N];

/* parses "name:on:x:y,..." into pos (starting from the defaults);
 * 0 = ok, -1 = bad string (pos left unchanged) */
int osd_layout_parse(const char *s, osd_pos_t pos[OSD_N]);

typedef struct {
	/* capture */
	int width;
	int height;
	int fps;
	int sensor_w;           /* sensor mode to ask for; 0 = the driver's default */
	int sensor_h;
	int vi_chn;             /* 0: rkisp_mainpath */
	char iq_dir[128];       /* empty: skip AIQ (colors will be wrong) */
	int mirror;
	int flip;

	/* encoder */
	rc_mode_t rc;
	int bitrate_kbps;       /* target (CBR) / average (VBR) */
	int max_bitrate_kbps;   /* VBR only; 0 = bitrate * 3/2 */
	int gop;                /* frames between IDR; GOP_AUTO until config_check */
	int stat_time;          /* RC statistics window, seconds */
	int slice_bytes;        /* 0 = one slice per frame */
	int intra_refresh;      /* 0 = off, else rows refreshed per frame */

	/* output */
	char dst_ip[64];
	int dst_port;
	int pkt_size;           /* max RTP packet size (mlink - 100 in OpenIPC) */
	int pt;                 /* RTP payload type: 97 = H.265 as majestic sends it */
	int preview_port;       /* wired preview on 127.0.0.1 (adb forward), 0 = off */

	/* DVR (TF card) */
	int dvr;                /* record from start */
	char dvr_dir[128];
	int dvr_segment;        /* seconds per file */
	int dvr_min_free;       /* MB kept free */
	int dvr_overwrite;      /* delete oldest files when full */
	int dvr_ts;             /* 1: .ts, 0: fragmented .mp4 */
	int dvr_buffer_kb;      /* ring between stream loop and card writer */
	int dvr_need_mount;     /* 1: dvr_dir must be a mount point of its own (Luckfox: the
				 * dvr partition); 0: any directory (ZERO 3W: on the root fs) */
	/* separate DVR stream (VI main path -> its own encoder); width 0 =
	 * record the link stream instead */
	int dvr_width, dvr_height;
	rc_mode_t dvr_rc;
	int dvr_bitrate_kbps;
	int dvr_gop;
	int dvr_osd;            /* 1: OSD in the recording (own encoder only) */
	int dvr_trigger;        /* 0 always, 1 arm: record from arm to dvr_arm_tail after disarm */
	int dvr_arm_tail;       /* s */
	int dvr_usb;            /* 1: record also when the board is on a PC (read by S99fpv) */
	int dvr_idle;           /* S99fpv -s dvr_idle=1 (on a PC, dvr_usb = 0): DVR ready, not
				 * started, arm does not start it; `fpv dvr start` does */
	int blackbox;           /* bblog: FC blackbox on UART4 (read by S99fpv) */
	int blackbox_baud;
	int blackbox_osd;       /* bblog -T: OSD telemetry decoded from the log */

	isp_settings_t isp;

	int osd;                /* experimental: burn a test OSD into the video */
	int osd_ext_port;       /* UDP on 127.0.0.1 for shapes from other programs, 0 = off */
	int osd_ext_ttl_ms;     /* their shapes vanish after this long without news */
	int frame_tap;          /* 1: luma copy of the link picture in /dev/shm */
	int frame_tap_fps;
	int frame_tap_scale;    /* keep every n-th pixel and row */
	osd_pos_t osd_pos[OSD_N];  /* osd_layout */

	int stats_interval;     /* seconds, 0 = off */

	/* adaptive link (alink.h): wfb_rx -p 160 delivers the ground's tunnel
	 * packets to alink_port; nothing arrives unless link_control = alink */
	int alink_port;         /* 0 = off */
	char alink_profiles[128];
	int alink_max_bitrate;  /* kbit/s ceiling, 0 = bitrate */
	int alink_fallback_ms;
	int alink_keyframe;
	int alink_signal;       /* 0 snr (ALINK_SIG_SNR), 1 score */
	int tx_backoff;         /* lower the bitrate while the radio drops packets */
	int wfb_cmd_port;       /* wfb_tx -C: MCS / FEC changes */
} rkfpv_config_t;

/* SC3336 modes (sc3336.c supported_modes): the full one is the driver's
 * default and what sensor = auto sets */
#define SENSOR_FULL_W 2304
#define SENSOR_FULL_H 1296
#define SENSOR_FULL_FPS 30
#define SENSOR_BIN_W 1152
#define SENSOR_BIN_H 648
#define SENSOR_BIN_FPS 60

void config_defaults(rkfpv_config_t *c);

/* Loads key=value pairs from path. Never fatal: a line with an unknown key
 * or a bad value is logged and ignored (that key keeps its default), so a
 * junk line cannot stop the video. Returns the number of ignored lines;
 * 0 for a missing file (logged), -1 if it exists but cannot be read. */
int config_load_file(rkfpv_config_t *c, const char *path);

/* gop = auto, and the most a number may ask for: two keyframes a second, so a
 * lost packet spoils the picture for half a second at most, at any fps.
 * Returns the frames between keyframes for c->gop at c->fps. */
#define GOP_AUTO 0
int config_gop(const rkfpv_config_t *c);

/* Cross-checks size / fps / sensor (and dvr_size) after loading. A
 * combination the sensor cannot deliver is logged and replaced by size
 * 1280x720, fps 30, sensor auto. Returns the number of fixes made. */
int config_check(rkfpv_config_t *c);

/* Applies one key=value. Returns 0 if ok, -1 if unknown key or bad value. */
int config_set(rkfpv_config_t *c, const char *key, const char *val);

void config_print(const rkfpv_config_t *c);

#endif
