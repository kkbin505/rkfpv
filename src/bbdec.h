/*
 * Streaming decoder for one Betaflight blackbox log (data version 2), for
 * OSD telemetry from the blackbox UART (bblog -T).
 *
 * Reads the field definitions from the log's own header ("H Field I name",
 * signed, predictor, encoding; same for P, S, G, H frames), then decodes
 * every frame, the way Betaflight's blackbox_decode does: all encodings
 * (signed / unsigned VB, NEG_14BIT, TAG8_8SVB, TAG2_3S32, TAG8_4S16,
 * TAG2_3SVARIABLE, NULL) and predictors (0..11).
 *
 * A frame is accepted only when the byte after it starts a valid frame; a
 * frame that does not parse is counted as corrupt, and decoding waits for
 * the next I frame (P frames are deltas from the frames before them).
 * Bytes can come in any chunks; nothing is lost between calls.
 */
#ifndef RKFPV_BBDEC_H
#define RKFPV_BBDEC_H

#include <stddef.h>
#include <stdint.h>

#define BBD_MAXF 96             /* fields per frame type */
#define BBD_NAME 32
#define BBD_BUF 8192            /* longest header line / frame bytes kept */

typedef struct {
	int n;
	char name[BBD_MAXF][BBD_NAME];
	uint8_t sign[BBD_MAXF], pred[BBD_MAXF], enc[BBD_MAXF];
} bbd_def_t;

typedef struct bbdec bbdec_t;

/* called after every decoded frame: type 'I', 'P' (main: d->cur), 'S'
 * (d->slow), 'G', 'H' (d->gps, d->home) */
typedef void (*bbd_frame_cb)(bbdec_t *d, char type, void *ctx);

struct bbdec {
	/* header */
	bbd_def_t def[5];               /* I P S G H */
	int data_version, i_interval, p_step;
	int minthrottle, vbatref, motor_min, bf_major;
	int acc_1g;                     /* "H acc_1G": accelerometer counts per 1 g */
	int in_header;                  /* still reading "H " lines */
	int unsupported;                /* an encoding / predictor we don't know: stop */
	char why[64];

	/* frame state (values as Betaflight's int32) */
	int32_t cur[BBD_MAXF], prev[BBD_MAXF], prev2[BBD_MAXF];
	int have_main;                  /* 0: wait for an I frame, 1: one, 2: two or more */
	int32_t slow[BBD_MAXF], gps[BBD_MAXF], home[BBD_MAXF];
	int have_home, have_gps;
	int32_t last_main_time;

	/* bytes not decoded yet */
	uint8_t buf[BBD_BUF];
	size_t len;

	/* field indexes (-1: not in this log) */
	int f_iter, f_time, f_vbat, f_amps, f_rssi, f_motor0, f_mode, f_gps_lat, f_gps_lon;
	int f_acc[3];                   /* accSmooth[0..2] */

	/* results */
	unsigned long frames, corrupt, events;
	int ended;                      /* log-end event seen */
	double mah;                     /* integrated from amperageLatest */
	int32_t mah_time;
	int have_mah_time;
	int32_t acc_peak[3];            /* main frame with the largest |acc| since bbd_acc_peak */
	int64_t acc_peak_sq;            /* its |acc|^2 in counts, -1 = none yet */

	bbd_frame_cb cb;
	void *ctx;
};

void bbd_init(bbdec_t *d, bbd_frame_cb cb, void *ctx);
void bbd_feed(bbdec_t *d, const uint8_t *p, size_t n);

/* latest values, from the frames decoded so far; return 0 if the log does
 * not have that field or no frame has been decoded yet */
int bbd_volts(const bbdec_t *d, float *v);      /* battery, V */
int bbd_amps(const bbdec_t *d, float *a);       /* current, A */
int bbd_rssi(const bbdec_t *d, int *r);         /* 0..1023 */
int bbd_modes(const bbdec_t *d, uint32_t *f);   /* Betaflight flightModeFlags */
/* acceleration (accSmooth, in g) of the frame with the largest magnitude
 * since the last call, then starts over: a 1 kHz log read a few times a
 * second keeps its short peaks (landings, crashes). 0: no acc in the log
 * or no frame since the last call. */
int bbd_acc_peak(bbdec_t *d, float g[3]);

#endif
