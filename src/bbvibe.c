/*
 * bbvibe: where does the vibration come from? Spectrum analysis of a
 * Betaflight blackbox log (.bbl), for troubleshooting jello / leftover
 * shake in Gyroflow-stabilised DVR footage.
 *
 *   bbvibe FILE.bbl [-l N] [-s FILE.sync] [-o FILE.vibe] [-j]
 *   bbvibe -r FILE.vibe                  print a saved analysis (JSON)
 *
 *   -l N   which log in the file (a flash download can hold several)  (1)
 *   -s     the .sync bblog wrote: puts the log's start in the video (offset_ms)
 *   -o     write the spectrogram for the configurator's viewer
 *   -j     JSON instead of text
 *
 * The gyro (gyroUnfilt = before Betaflight's filters, and gyroADC = after)
 * is cut into windows of 256 samples every 128 (Hann), and each window's
 * spectrum is one column of the spectrogram. Their average gives the peaks:
 * frequency, axis, strength, and the moment each one was strongest. A short
 * rule table turns the strongest peak into a likely cause.
 *
 * Levels are amplitudes in dB re 1 deg/s: a sine of A deg/s reads 20 log10 A,
 * both as a peak and as the band level (the band's power as one sine).
 *
 * Two passes over the log (the first finds the logging rate), so nothing but
 * the spectrogram itself is held in memory; the file is mmap'ed.
 *
 * .vibe file: "RKVIBE1\n", u32 little-endian length, that many bytes of JSON
 * (sizes, scale, peaks, hints), then cols x channels x 128 bytes (spectrum)
 * and cols x channels bytes (band level). A byte is 0 for no data (a gap in
 * the log), else 1..255 for db_min..db_max.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bbdec.h"

#define NFFT 256
#define HOP 128
#define BINS (NFFT / 2)
#define MAXCH 6
#define DB_MIN -30.0
#define DB_MAX 40.0
#define SKIP_S 3.0              /* take-off and landing: not in the peaks */
#define BAND_LO 80.0            /* band level: motors and props */
#define BAND_HI 500.0
#define PEAK_MIN_HZ 20.0        /* below: flying, not vibration */
#define MAXPEAKS 6

static const char HDR[] = "H Product:Blackbox flight data recorder";
static const char *const AXIS[3] = { "roll", "pitch", "yaw" };

typedef struct {
	int axis;
	double hz, db, filt_db, at_s, width_hz;
	int filt, narrow, k;
} peak_t;

typedef struct {
	/* fields (indexes in the main frame), found at the first frame */
	int ready, f_time, f_raw[3], f_filt[3];
	int nch, ch_field[MAXCH], ch_axis[MAXCH], ch_raw[MAXCH];
	/* time */
	int have_t;
	uint32_t last_t;
	int64_t t;                      /* us since the first frame */
	/* pass 1 */
	uint64_t frames;
	uint32_t *hist;                 /* dt histogram, 1 us bins */
	/* pass 2 */
	int pass;
	double fs, dt;                  /* Hz, us */
	int64_t gap_us;
	float ring[MAXCH][NFFT];
	uint64_t run;                   /* samples in the current gap-free stretch */
	int cols;
	uint8_t *spec, *level;
	double *sumsq;                  /* [ch][BINS] over the analysis columns */
	double maxdb[MAXCH][BINS];
	int maxcol[MAXCH][BINS];
	long ncols_avg, filled;
	double band_sum[MAXCH];
	int k_lo, k_hi;
	double duration;
} ctx_t;

/* ---------------------------------------------------------------- FFT */

static double g_win[NFFT], g_sumw, g_sumw2, g_cos[NFFT / 2], g_sin[NFFT / 2];
static int g_rev[NFFT];

static void fft_init(void)
{
	g_sumw = g_sumw2 = 0;
	for (int n = 0; n < NFFT; n++) {
		g_win[n] = 0.5 - 0.5 * cos(2 * M_PI * n / NFFT);
		g_sumw += g_win[n];
		g_sumw2 += g_win[n] * g_win[n];
	}
	for (int k = 0; k < NFFT / 2; k++) {
		g_cos[k] = cos(2 * M_PI * k / NFFT);
		g_sin[k] = -sin(2 * M_PI * k / NFFT);
	}
	int bits = 0;
	while ((1 << bits) < NFFT)
		bits++;
	for (int i = 0; i < NFFT; i++) {
		int r = 0;
		for (int b = 0; b < bits; b++)
			if (i & (1 << b))
				r |= 1 << (bits - 1 - b);
		g_rev[i] = r;
	}
}

static void fft(double *re, double *im)
{
	for (int i = 0; i < NFFT; i++)
		if (i < g_rev[i]) {
			double t = re[i]; re[i] = re[g_rev[i]]; re[g_rev[i]] = t;
			t = im[i]; im[i] = im[g_rev[i]]; im[g_rev[i]] = t;
		}
	for (int len = 2; len <= NFFT; len <<= 1) {
		int step = NFFT / len;
		for (int i = 0; i < NFFT; i += len)
			for (int j = 0; j < len / 2; j++) {
				double wr = g_cos[j * step], wi = g_sin[j * step];
				int a = i + j, b = a + len / 2;
				double xr = re[b] * wr - im[b] * wi, xi = re[b] * wi + im[b] * wr;
				re[b] = re[a] - xr; im[b] = im[a] - xi;
				re[a] += xr; im[a] += xi;
			}
	}
}

static double to_db(double amp) { return 20 * log10(amp > 1e-6 ? amp : 1e-6); }

static uint8_t qdb(double db)
{
	double q = (db - DB_MIN) / (DB_MAX - DB_MIN) * 254.0;
	if (q < 0) q = 0;
	if (q > 254) q = 254;
	return (uint8_t)(lround(q) + 1);
}

/* ------------------------------------------------------------ the log */

static int field(const bbd_def_t *def, const char *name)
{
	for (int i = 0; i < def->n; i++)
		if (!strcmp(def->name[i], name))
			return i;
	return -1;
}

static void find_fields(bbdec_t *d, ctx_t *c)
{
	const bbd_def_t *I = &d->def[0];
	char n[32];
	c->f_time = field(I, "time");
	for (int a = 0; a < 3; a++) {
		snprintf(n, sizeof n, "gyroUnfilt[%d]", a);
		c->f_raw[a] = field(I, n);
		snprintf(n, sizeof n, "gyroADC[%d]", a);
		c->f_filt[a] = field(I, n);
	}
	c->nch = 0;
	for (int raw = 1; raw >= 0; raw--)
		for (int a = 0; a < 3; a++) {
			int f = raw ? c->f_raw[a] : c->f_filt[a];
			if (f < 0)
				continue;
			c->ch_field[c->nch] = f;
			c->ch_axis[c->nch] = a;
			c->ch_raw[c->nch] = raw;
			c->nch++;
		}
	c->ready = 1;
}

/* one gap-free window ends at the newest sample: a spectrogram column */
static void column(ctx_t *c)
{
	int64_t start = c->t - (int64_t)llround((NFFT - 1) * c->dt);
	int col = (int)llround(start / (HOP * c->dt));
	if (col < 0 || col >= c->cols)
		return;
	double center_s = (start + NFFT / 2.0 * c->dt) / 1e6;
	int avg = center_s >= SKIP_S && center_s <= c->duration - SKIP_S;
	if (c->duration < 2 * SKIP_S + 2 * NFFT * c->dt / 1e6)
		avg = 1;                /* short log: use all of it */
	int head = (int)(c->run % NFFT);  /* oldest sample */
	for (int ch = 0; ch < c->nch; ch++) {
		double re[NFFT], im[NFFT], mean = 0;
		for (int n = 0; n < NFFT; n++)
			mean += c->ring[ch][(head + n) % NFFT];
		mean /= NFFT;
		for (int n = 0; n < NFFT; n++) {
			re[n] = (c->ring[ch][(head + n) % NFFT] - mean) * g_win[n];
			im[n] = 0;
		}
		fft(re, im);
		uint8_t *row = c->spec + ((size_t)col * c->nch + ch) * BINS;
		double band = 0;
		for (int k = 0; k < BINS; k++) {
			double p = re[k] * re[k] + im[k] * im[k];
			double db = to_db(2 * sqrt(p) / g_sumw);
			row[k] = qdb(db);
			if (k >= c->k_lo && k <= c->k_hi)
				band += p;
			if (avg) {
				c->sumsq[ch * BINS + k] += p;
				if (db > c->maxdb[ch][k] || !c->ncols_avg) {
					c->maxdb[ch][k] = db;
					c->maxcol[ch][k] = col;
				}
			}
		}
		/* the band's mean square, as the amplitude of one sine with that power */
		double ms = 2 * band / (NFFT * g_sumw2);
		c->level[(size_t)col * c->nch + ch] = qdb(to_db(sqrt(2 * ms)));
		if (avg)
			c->band_sum[ch] += ms;
	}
	if (avg)
		c->ncols_avg++;
	c->filled++;
}

static void on_frame(bbdec_t *d, char type, void *arg)
{
	ctx_t *c = arg;
	if (type != 'I' && type != 'P')
		return;
	if (!c->ready)
		find_fields(d, c);
	if (c->f_time < 0 || !c->nch)
		return;
	uint32_t tv = (uint32_t)d->cur[c->f_time];
	int64_t dt = 0;
	if (c->have_t) {
		dt = (int64_t)(uint32_t)(tv - c->last_t);
		if (dt <= 0 || dt > 2000000)
			dt = -1;          /* time went backwards or a long hole: a gap */
		else
			c->t += dt;
	}
	c->have_t = 1;
	c->last_t = tv;
	if (c->pass == 1) {
		c->frames++;
		if (dt > 0 && dt < 20000)
			c->hist[dt]++;
		return;
	}
	if (dt < 0 || dt > c->gap_us)
		c->run = 0;           /* restart the windows after a gap */
	for (int ch = 0; ch < c->nch; ch++)
		c->ring[ch][c->run % NFFT] = (float)d->cur[c->ch_field[ch]];
	c->run++;
	if (c->run >= NFFT && (c->run - NFFT) % HOP == 0)
		column(c);
}

static int run_pass(const uint8_t *p, size_t n, ctx_t *c, char *why, size_t whyn)
{
	static bbdec_t d;            /* large: not on the stack */
	bbd_init(&d, on_frame, c);
	c->ready = 0;
	c->have_t = 0;
	c->t = 0;
	c->run = 0;
	for (size_t o = 0; o < n; o += 65536) {
		bbd_feed(&d, p + o, n - o < 65536 ? n - o : 65536);
		if (d.unsupported) {
			snprintf(why, whyn, "log not readable: %s", d.why);
			return -1;
		}
	}
	if (c->pass == 1 && !d.frames) {
		snprintf(why, whyn, "no frames decoded (not a Betaflight blackbox log?)");
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------------ results */

static double avg_db(const ctx_t *c, int ch, int k)
{
	return to_db(2 * sqrt(c->sumsq[ch * BINS + k] / (c->ncols_avg ? c->ncols_avg : 1)) / g_sumw);
}

static int chan(const ctx_t *c, int axis, int raw)
{
	for (int ch = 0; ch < c->nch; ch++)
		if (c->ch_axis[ch] == axis && c->ch_raw[ch] == raw)
			return ch;
	return -1;
}

static int cmp_db(const void *a, const void *b)
{
	double x = ((const peak_t *)a)->db, y = ((const peak_t *)b)->db;
	return x < y ? 1 : x > y ? -1 : 0;
}

static int cmp_dbl(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return x < y ? -1 : x > y;
}

static int find_peaks(const ctx_t *c, int have_raw, peak_t *out)
{
	peak_t all[3 * 3];
	int na = 0;
	int k0 = (int)ceil(PEAK_MIN_HZ * NFFT / c->fs);
	if (k0 < 3) k0 = 3;
	for (int a = 0; a < 3; a++) {
		int ch = chan(c, a, have_raw);
		if (ch < 0)
			continue;
		double db[BINS], sorted[BINS];
		int m = 0;
		for (int k = 0; k < BINS; k++)
			db[k] = avg_db(c, ch, k);
		for (int k = k0; k < BINS - 1; k++)
			sorted[m++] = db[k];
		if (m < 5)
			continue;
		qsort(sorted, m, sizeof *sorted, cmp_dbl);
		double floor_db = sorted[m / 2];
		peak_t mine[BINS];
		int nm = 0;
		for (int k = k0; k < BINS - 2; k++) {
			if (db[k] < db[k - 1] || db[k] < db[k + 1] || db[k] < db[k - 2] || db[k] < db[k + 2])
				continue;
			if (db[k] < floor_db + 6 || db[k] < 0)
				continue;
			double A = db[k - 1], B = db[k], C = db[k + 1], den = A - 2 * B + C;
			double delta = den ? 0.5 * (A - C) / den : 0;
			int l = k, r = k;
			while (l > 0 && db[l] > B - 6) l--;
			while (r < BINS - 1 && db[r] > B - 6) r++;
			peak_t p = { .axis = a, .hz = (k + delta) * c->fs / NFFT, .db = B, .k = k,
				     .width_hz = (r - l - 1) * c->fs / NFFT, .narrow = r - l - 1 <= 6 };
			p.at_s = (c->maxcol[ch][k] * HOP + NFFT / 2.0) * c->dt / 1e6;
			int fch = have_raw ? chan(c, a, 0) : -1;
			if (fch >= 0) {
				p.filt = 1;
				p.filt_db = avg_db(c, fch, k);
			}
			mine[nm++] = p;
		}
		qsort(mine, nm, sizeof *mine, cmp_db);
		for (int i = 0; i < nm && i < 3; i++)
			all[na++] = mine[i];
	}
	qsort(all, na, sizeof *all, cmp_db);
	int n = na < MAXPEAKS ? na : MAXPEAKS;
	memcpy(out, all, n * sizeof *out);
	return n;
}

static const char *strength(double db) { return db >= 20 ? "strong" : db >= 10 ? "medium" : "weak"; }

/* each hint has an id too, for the configurator (translated there) */
#define HINT(id_, text_) do { ids[n] = id_; h[n++] = text_; } while (0)
static int hints(const ctx_t *c, const peak_t *pk, int np, int have_raw, const char **h, const char **ids)
{
	int n = 0;
	if (!np) {
		HINT("quiet", "No clear vibration peak above 20 Hz: the gyro is quiet. If the footage still shakes, "
			 "look at the camera mount itself (the FC's gyro does not feel the camera).");
	} else {
		const peak_t *t = &pk[0];
		int multi = 0;
		/* the same source shows on other axes too; motor noise moves with
		 * throttle, so their averaged peaks land a little apart */
		for (int i = 1; i < np; i++)
			if (pk[i].axis != t->axis && pk[i].db >= t->db - 10 &&
			    fabs(pk[i].hz - t->hz) <= fmax(2.5 * c->fs / NFFT, 0.2 * t->hz))
				multi = 1;
		if (t->hz >= BAND_LO) {
			if (t->axis == 2 && !multi)
				HINT("yaw", "Strongest on yaw only, 80 Hz and up: check motor screws, a bent bell or a loose motor.");
			else if (t->narrow)
				HINT("props", "A narrow peak at 80 Hz and up (motor / prop range): check the props first (bent, "
					 "chipped, unbalanced, or not seated), then motor bearings and screws.");
			else
				HINT("broad", "Broad noise at 80 Hz and up: usually motor noise that moves with throttle (every quad "
					 "has it; the RPM filter takes it out of the PID loop). In the spectrogram, a line that rises "
					 "and falls with throttle is motors / props, one that stays at one frequency is the frame. "
					 "If it is strong, check props and motor bearings.");
		} else {
			HINT("frame", "Strongest at 20-80 Hz (frame range): loose frame screws, a cracked arm, the camera "
				 "mount, or a stack soft-mount that is too soft or too hard. Propwash in turns also shows here.");
		}
		if (t->filt && t->filt_db >= 10)
			HINT("pid", "This peak is still strong after Betaflight's filters, so it reaches the PID loop too "
				 "(hot motors, oscillation): fix the cause, or check the notch / RPM filter settings.");
	}
	if (!have_raw)
		HINT("unfilt", "The log has no gyroUnfilt, only gyroADC (after Betaflight's filters), which hides vibration. "
			 "For this analysis, log the unfiltered gyro too (Blackbox: Gyro (unfiltered)).");
	HINT("gyroflow", "For Gyroflow: the camera's rolling shutter turns shake above about 15 Hz into jello that "
		 "stabilisation can only partly undo, so the fix is mechanical. The FC's gyro feels the FC, "
		 "not the camera: a soft-mounted FC and a hard-mounted camera can differ.");
	return n;
}

/* ------------------------------------------------------------ output */

static void jstr(FILE *f, const char *s)
{
	fputc('"', f);
	for (; *s; s++) {
		unsigned char ch = (unsigned char)*s;
		if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
		else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
		else fputc(ch, f);
	}
	fputc('"', f);
}

typedef struct {
	int log, logs, have_raw, np, nh, have_off;
	double offset_ms, band_db[MAXCH];
	char firmware[96];
	const char *hint[8], *hint_id[8], *warn[2], *warn_id[2];
	int nw;
	peak_t pk[MAXPEAKS];
} result_t;

static void write_json(FILE *f, const ctx_t *c, const result_t *r, const char *vibe)
{
	fprintf(f, "{\"ok\":true,\"version\":1,\"log\":%d,\"logs\":%d,\"firmware\":", r->log, r->logs);
	jstr(f, r->firmware);
	fprintf(f, ",\"fs\":%.3f,\"duration_s\":%.3f,\"frames\":%llu,\"nyquist_hz\":%.1f,"
		   "\"nfft\":%d,\"hop\":%d,\"bins\":%d,\"cols\":%d,\"col_dt\":%.6f,\"t0\":%.6f,"
		   "\"db_min\":%.1f,\"db_max\":%.1f,\"band_hz\":[%.1f,%.1f],\"raw\":%s,\"offset_ms\":",
		c->fs, c->duration, (unsigned long long)c->frames, c->fs / 2, NFFT, HOP, BINS, c->cols,
		HOP * c->dt / 1e6, NFFT / 2.0 * c->dt / 1e6, DB_MIN, DB_MAX,
		c->k_lo * c->fs / NFFT, c->k_hi * c->fs / NFFT, r->have_raw ? "true" : "false");
	if (r->have_off) fprintf(f, "%.1f", r->offset_ms);
	else fputs("null", f);
	fputs(",\"channels\":[", f);
	for (int ch = 0; ch < c->nch; ch++)
		fprintf(f, "%s{\"axis\":\"%s\",\"raw\":%s,\"band_db\":%.1f}", ch ? "," : "",
			AXIS[c->ch_axis[ch]], c->ch_raw[ch] ? "true" : "false", r->band_db[ch]);
	fputs("],\"peaks\":[", f);
	for (int i = 0; i < r->np; i++) {
		const peak_t *p = &r->pk[i];
		fprintf(f, "%s{\"axis\":\"%s\",\"hz\":%.1f,\"db\":%.1f,\"strength\":\"%s\",\"narrow\":%s,"
			   "\"width_hz\":%.1f,\"at_s\":%.2f,\"filtered_db\":",
			i ? "," : "", AXIS[p->axis], p->hz, p->db, strength(p->db), p->narrow ? "true" : "false",
			p->width_hz, p->at_s);
		if (p->filt) fprintf(f, "%.1f}", p->filt_db);
		else fputs("null}", f);
	}
	fputs("],\"hints\":[", f);
	for (int i = 0; i < r->nh; i++) { if (i) fputc(',', f); jstr(f, r->hint[i]); }
	fputs("],\"hint_ids\":[", f);
	for (int i = 0; i < r->nh; i++) { if (i) fputc(',', f); jstr(f, r->hint_id[i]); }
	fputs("],\"warnings\":[", f);
	for (int i = 0; i < r->nw; i++) { if (i) fputc(',', f); jstr(f, r->warn[i]); }
	fputs("],\"warning_ids\":[", f);
	for (int i = 0; i < r->nw; i++) { if (i) fputc(',', f); jstr(f, r->warn_id[i]); }
	fputc(']', f);
	if (vibe) { fputs(",\"vibe\":", f); jstr(f, vibe); }
	fputs("}", f);
}

static void fmt_time(char *b, size_t n, double s)
{
	int m = (int)(s / 60);
	snprintf(b, n, "%d:%04.1f", m, s - 60 * m);
}

static void write_text(const ctx_t *c, const result_t *r)
{
	printf("log %d of %d%s%s\n", r->log, r->logs, *r->firmware ? ": " : "", r->firmware);
	printf("%.0f Hz logging, %.1f s, %s\n", c->fs, c->duration,
	       r->have_raw ? "gyro before (gyroUnfilt) and after (gyroADC) Betaflight's filters"
			   : "gyroADC only (after Betaflight's filters)");
	printf("vibration visible up to %.0f Hz; %.0f-%.0f Hz level (dB re 1 deg/s):",
	       c->fs / 2, c->k_lo * c->fs / NFFT, c->k_hi * c->fs / NFFT);
	for (int a = 0; a < 3; a++) {
		int ch = chan(c, a, r->have_raw);
		if (ch >= 0)
			printf(" %s %.0f", AXIS[a], r->band_db[ch]);
	}
	printf("\n");
	for (int i = 0; i < r->nw; i++)
		printf("WARNING: %s\n", r->warn[i]);
	printf("\n");
	if (r->np) {
		printf("%-9s %-6s %-14s %-16s %s\n", "peak", "axis", "strength", r->have_raw ? "raw -> filtered" : "",
		       "strongest at");
		for (int i = 0; i < r->np; i++) {
			const peak_t *p = &r->pk[i];
			char hz[16], st[24], rf[24] = "", at[16];
			snprintf(hz, sizeof hz, "%.0f Hz", p->hz);
			snprintf(st, sizeof st, "%s %.0f dB", strength(p->db), p->db);
			if (p->filt)
				snprintf(rf, sizeof rf, "%.0f -> %.0f dB", p->db, p->filt_db);
			fmt_time(at, sizeof at, p->at_s);
			printf("%-9s %-6s %-14s %-16s %s\n", hz, AXIS[p->axis], st, rf, at);
		}
		printf("\n");
	}
	for (int i = 0; i < r->nh; i++)
		printf("- %s\n", r->hint[i]);
}

static int write_vibe(const char *path, const ctx_t *c, const result_t *r)
{
	char tmp[1024];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return -1;
	char *js = NULL;
	size_t jl = 0;
	FILE *m = open_memstream(&js, &jl);
	write_json(m, c, r, NULL);
	fclose(m);
	uint8_t len[4] = { jl & 255, (jl >> 8) & 255, (jl >> 16) & 255, (jl >> 24) & 255 };
	size_t cells = (size_t)c->cols * c->nch;
	int ok = fwrite("RKVIBE1\n", 1, 8, f) == 8 && fwrite(len, 1, 4, f) == 4 &&
		 fwrite(js, 1, jl, f) == jl && fwrite(c->spec, 1, cells * BINS, f) == cells * BINS &&
		 fwrite(c->level, 1, cells, f) == cells;
	free(js);
	ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
	if (fclose(f) || !ok || rename(tmp, path)) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

static int read_vibe(const char *path)
{
	FILE *f = fopen(path, "rb");
	uint8_t h[12];
	if (!f || fread(h, 1, 12, f) != 12 || memcmp(h, "RKVIBE1\n", 8)) {
		fprintf(stderr, "bbvibe: %s: not a .vibe file\n", path);
		if (f) fclose(f);
		return 1;
	}
	size_t n = h[8] | h[9] << 8 | h[10] << 16 | (size_t)h[11] << 24;
	char *js = malloc(n + 1);
	if (!js || fread(js, 1, n, f) != n) {
		fprintf(stderr, "bbvibe: %s: cut short\n", path);
		fclose(f);
		free(js);
		return 1;
	}
	js[n] = 0;
	/* the stored JSON, plus where it is */
	printf("%.*s,\"vibe\":", (int)(n - 1), js);
	jstr(stdout, path);
	printf(",\"cached\":true}\n");
	fclose(f);
	free(js);
	return 0;
}

/* .sync: "log=N offset_ms=X ..." per log */
static int sync_offset(const char *path, int log, double *ms)
{
	FILE *f = fopen(path, "r");
	char line[512];
	int found = 0;
	while (f && fgets(line, sizeof line, f)) {
		int l;
		const char *o = strstr(line, "offset_ms=");
		if (sscanf(line, "log=%d", &l) == 1 && l == log && o) {
			*ms = atof(o + 10);
			found = 1;
		}
	}
	if (f)
		fclose(f);
	return found;
}

static void usage(void)
{
	fprintf(stderr, "usage: bbvibe FILE.bbl [-l N] [-s FILE.sync] [-o FILE.vibe] [-j]\n"
			"       bbvibe -r FILE.vibe\n");
}

int main(int argc, char **argv)
{
	const char *in = NULL, *syncf = NULL, *out = NULL, *readf = NULL;
	int log = 1, json = 0, opt;
	while ((opt = getopt(argc, argv, "l:s:o:jr:h")) != -1) {
		switch (opt) {
		case 'l': log = atoi(optarg); break;
		case 's': syncf = optarg; break;
		case 'o': out = optarg; break;
		case 'j': json = 1; break;
		case 'r': readf = optarg; break;
		default: usage(); return 2;
		}
	}
	if (readf)
		return read_vibe(readf);
	if (optind != argc - 1 || log < 1) {
		usage();
		return 2;
	}
	in = argv[optind];

#define FAIL(...) do { char m_[512]; snprintf(m_, sizeof m_, __VA_ARGS__);                    \
		if (json) { printf("{\"ok\":false,\"error\":"); jstr(stdout, m_); printf("}\n"); } \
		else fprintf(stderr, "bbvibe: %s\n", m_);                                       \
		return 1; } while (0)

	int fd = open(in, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st))
		FAIL("%s: %s", in, strerror(errno));
	if (st.st_size < (off_t)sizeof HDR)
		FAIL("%s: too short for a blackbox log", in);
	const uint8_t *map = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (map == MAP_FAILED)
		FAIL("%s: %s", in, strerror(errno));

	/* the logs in the file: each starts at a header */
	const uint8_t *starts[256];
	int logs = 0;
	for (const uint8_t *p = map; logs < 256;) {
		p = memmem(p, map + st.st_size - p, HDR, sizeof HDR - 1);
		if (!p)
			break;
		starts[logs++] = p;
		p += sizeof HDR - 1;
	}
	if (!logs)
		FAIL("%s: no Betaflight blackbox log in it", in);
	if (log > logs)
		FAIL("%s has %d log(s), not %d", in, logs, log);
	const uint8_t *lp = starts[log - 1];
	size_t ln = (size_t)((log < logs ? starts[log] : map + st.st_size) - lp);

	result_t r = { .log = log, .logs = logs };
	const uint8_t *fw = memmem(lp, ln < 65536 ? ln : 65536, "H Firmware revision:", 20);
	if (fw) {
		size_t i = 0;
		fw += 20;
		while (i + 1 < sizeof r.firmware && fw + i < lp + ln && fw[i] != '\n' && fw[i] >= 0x20)
			i++;
		memcpy(r.firmware, fw, i);
		r.firmware[i] = 0;
	}

	fft_init();
	ctx_t *c = calloc(1, sizeof *c);
	c->hist = calloc(20000, sizeof *c->hist);
	if (!c || !c->hist)
		FAIL("out of memory");
	char why[256];

	/* pass 1: the logging rate (median frame interval) and the length */
	c->pass = 1;
	if (run_pass(lp, ln, c, why, sizeof why))
		FAIL("%s", why);
	if (c->f_time < 0)
		FAIL("the log has no time field");
	if (!c->nch)
		FAIL("the log has no gyro (log Gyro in Betaflight's blackbox settings)");
	uint64_t total = 0, half = 0;
	for (int i = 0; i < 20000; i++)
		total += c->hist[i];
	int med = 0;
	for (; med < 20000 && half * 2 < total; med++)
		half += c->hist[med];
	if (!total || med < 2)
		FAIL("could not find the logging rate");
	med--;                          /* the bin that holds the median */
	/* the mean interval near the median (within 20 %): Betaflight's loop
	 * jitter averages out, gaps and doubled frames don't count */
	{
		double s = 0, w = 0;
		for (int i = med * 8 / 10; i <= med * 12 / 10 && i < 20000; i++)
			if (i > 0) { s += (double)i * c->hist[i]; w += c->hist[i]; }
		c->dt = w ? s / w : med;
	}
	c->fs = 1e6 / c->dt;
	c->gap_us = (int64_t)(1.5 * c->dt);
	c->duration = c->t / 1e6;
	if (c->frames < NFFT)
		FAIL("log too short: %llu frames, need at least %d", (unsigned long long)c->frames, NFFT);
	c->k_lo = (int)ceil(BAND_LO * NFFT / c->fs);
	c->k_hi = (int)floor((BAND_HI < c->fs / 2 ? BAND_HI : c->fs / 2) * NFFT / c->fs);
	if (c->k_hi > BINS - 1) c->k_hi = BINS - 1;
	if (c->k_lo >= c->k_hi) {      /* slow log: the band is whatever fits */
		c->k_lo = (int)ceil(PEAK_MIN_HZ * NFFT / c->fs);
		c->k_hi = BINS - 1;
	}
	c->cols = (int)(c->t / (HOP * c->dt)) + 1;
	c->spec = calloc((size_t)c->cols * c->nch, BINS);
	c->level = calloc((size_t)c->cols * c->nch, 1);
	c->sumsq = calloc((size_t)c->nch * BINS, sizeof *c->sumsq);
	if (!c->spec || !c->level || !c->sumsq)
		FAIL("out of memory (%d columns)", c->cols);

	/* pass 2: the spectrogram */
	c->pass = 2;
	if (run_pass(lp, ln, c, why, sizeof why))
		FAIL("%s", why);
	if (!c->filled)
		FAIL("no stretch of %d frames without a gap: the log is too broken to analyse", NFFT);

	r.have_raw = chan(c, 0, 1) >= 0 || chan(c, 1, 1) >= 0;
	for (int ch = 0; ch < c->nch; ch++)
		r.band_db[ch] = to_db(sqrt(2 * c->band_sum[ch] / (c->ncols_avg ? c->ncols_avg : 1)));
	r.np = find_peaks(c, r.have_raw, r.pk);
	r.nh = hints(c, r.pk, r.np, r.have_raw, r.hint, r.hint_id);
	if (c->fs / 2 < 200)
		r.warn_id[r.nw] = "slow", r.warn[r.nw++] = "Logged too slowly to see motor and prop vibration (it shows up folded into "
				 "false lower peaks). Log at 1 kHz or more for this analysis (blackbox_sample_rate).";
	if (syncf)
		r.have_off = sync_offset(syncf, log, &r.offset_ms);

	if (out && write_vibe(out, c, &r))
		FAIL("%s: cannot write: %s", out, strerror(errno));
	if (json) {
		write_json(stdout, c, &r, out);
		printf("\n");
	} else {
		write_text(c, &r);
	}
	return 0;
}
