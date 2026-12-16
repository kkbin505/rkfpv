/*
 * bblog: Betaflight serial blackbox logger.
 *
 * The flight controller streams its blackbox log over a UART
 * (blackbox_device = SERIAL, port function "Blackbox logging"). bblog saves
 * the bytes as they come, unchanged, as a .bbl file next to the DVR
 * recordings, for Gyroflow / Blackbox Explorer:
 *
 *   - a log starts at Betaflight's first header line
 *     ("H Product:Blackbox flight data recorder"), bytes before it (noise
 *     on the line, a half log from before we started) are dropped;
 *   - it ends at the log-end event ("End of log" + NUL), at the next
 *     header, or after -t ms without a byte (power lost, cable pulled);
 *   - its file is named after the recording that was being written when it
 *     started: rec_0012_03.mp4 -> rec_0012_03.bbl (read from rkfpv's
 *     /tmp/dvr.status). A second arm in the same segment is appended to the
 *     same file: a .bbl holds any number of logs back to back.
 *   - no recording running (no card, DVR stopped): the log is not saved.
 *   - -o -: no card at all; nothing is ever saved, but the log is still
 *     decoded for the OSD (-T) and arm / disarm still go to rkfpv (-P).
 *   - -s -: no DVR pairing, logs go to <dir>/log_001.bbl, log_002.bbl, ...
 *     (the loopback self test).
 *
 * With -P (rkfpv's pid file) a log start is the flight controller arming:
 *   - bblog sends rkfpv SIGRTMIN: rkfpv ends the current recording and
 *     starts the next file at once (an IDR), or starts recording at all
 *     (dvr_trigger = arm). The log's bytes are kept in RAM until
 *     /tmp/dvr.status names that new file (at most 2 s, then the file that
 *     is recording, if any), so a flight and its .bbl begin together;
 *   - at the log's end (disarm) it sends SIGRTMIN+1;
 *   - sync: the board's clock (CLOCK_MONOTONIC) is shared by the camera
 *     timestamps and bblog's reads. bblog notes when the first frame of the
 *     log (an I frame: loopIteration, time) arrives, and rkfpv puts the
 *     first video frame's timestamp of the file in dvr.status (start_us).
 *     Their difference is where the log's first frame lies in the video,
 *     written as one line per log to rec_SSSS_NN.sync (offset_ms) for
 *     Gyroflow. A read gets its bytes a little after they arrived; the time
 *     of each byte is taken back from the end of the read by its position
 *     at the line's byte time (10 bits / baud).
 *
 * Data is flushed and fsync'ed every 2 s and at the end of every log, so a
 * power cut loses at most ~2 s.
 *
 * Arm state without a header (-P): Betaflight sends blackbox data only while
 * it logs (blackbox_mode NORMAL: while armed), but the header only once, at
 * the log's start. When bblog (or the UART) comes up mid-flight, or the FC
 * resumes a paused log after more than -t ms of silence, data arrives with
 * no header. After HEADLESS_MS of steady data (HEADLESS_BYTES at least)
 * bblog counts the FC as armed: state=headless, SIGRTMIN to rkfpv (so
 * dvr_trigger = arm records), SIGRTMIN+1 after -t ms of silence or at an
 * "End of log". Those bytes are not saved (no header: no tool can decode
 * them; counted as dropped) and give no OSD telemetry or .sync.
 * bblog exiting is not a disarm: no SIGRTMIN+1 then, and the status says
 * state=stopped; rkfpv falls back to the MAVLink armed flag.
 *
 * With -T port, the log is also decoded (bbdec.c) and its battery voltage,
 * current, mAh, RSSI and flight mode go out five times a second as MAVLink
 * (HEARTBEAT, SYS_STATUS, BATTERY_STATUS, RC_CHANNELS) to 127.0.0.1:port,
 * where rkfpv's OSD reads the FC's telemetry: an FC with no UART left for
 * MAVLink still gets an OSD. A running log means armed (blackbox_mode =
 * NORMAL); at the log's end a disarmed HEARTBEAT goes out, then nothing
 * (the FC sends nothing while disarmed). Values the log does not contain
 * (Betaflight: blackbox fields Battery, RSSI) are not sent.
 *
 *   bblog [-d /dev/ttyS4] [-b 1500000] [-o /mnt/dvr] [-s /tmp/dvr.status]
 *         [-S /tmp/bblog.status] [-t 2000] [-n 0] [-P pidfile] [-T port]
 */
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bbdec.h"
#include "serial.h"

#define HDR "H Product:Blackbox flight data recorder"
#define END "End of log"
#define HDR_LEN (sizeof(HDR) - 1)
#define END_LEN (sizeof(END) - 1)
#define TAIL (HDR_LEN - 1)               /* bytes kept to find a marker split across reads */
#define CHUNK 4096

static volatile sig_atomic_t g_quit;
static void on_signal(int s) { (void)s; g_quit = 1; }

static uint64_t now_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static uint64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

#define HEADLESS_MS 1000         /* steady data this long without a header = armed */
#define HEADLESS_BYTES 4096
#define HEADLESS_GAP_MS 500      /* a pause this long restarts the count */

#define PEND_MAX (384 * 1024)         /* ~2 s at 2 Mbaud while the new file starts */
#define PEND_MS  2000

/* the first frame after the header: I frame (loopIteration, time) or a
 * logging-resume event (the same two values) or a sync beep (time) */
enum { SP_LINE, SP_HLINE, SP_FIELDS, SP_EVTYPE, SP_DONE, SP_FAIL };

typedef struct {
	const char *dir, *dvr_status, *status, *pidfile;
	int baud;
	/* arm: bytes held until rkfpv's new file is named */
	int pending;
	uint8_t *pend;
	size_t pend_len;
	uint64_t pend_since;
	char prev_file[64];             /* recording at arm */
	long long video_start;          /* start_us of the log's file, -1 unknown */
	/* sync of the current log */
	int sp, sp_field, sp_nfields, sp_shift;
	uint64_t sp_v, loop_it, fc_time;
	int64_t t_hdr, t_first;         /* board us: header, first frame */
	int sync_done;
	double last_offset_ms;
	int have_offset;
	/* the read being processed: its end time and length, for byte times */
	uint64_t rx_us;
	size_t rx_n;
	int logging;            /* inside a log (saved or not) */
	int headless;           /* logging: data without a header (not saved) */
	uint64_t nh_since, nh_last, nh_bytes;   /* data seen outside a log */
	int exiting;            /* bblog stops: not a disarm */
	FILE *f;                /* NULL while logging: not saved (no DVR / error) */
	char name[64];          /* file of the current / last log */
	const char *why;        /* not saved: why */
	int want_nul;           /* "End of log" seen at the end of a read: take its NUL */
	/* the last bytes of a read are written only with the next one: a
	 * marker split across two reads must not leave half of it in the
	 * previous log. They stay in the reader's tail, copied here for an
	 * end by timeout. */
	uint8_t hold[TAIL];
	size_t hold_len;
	uint64_t log_bytes, total_bytes, dropped, logs, errors;
	uint64_t last_rx, last_sync;
	int seq;                /* -s -: next log_NNN */
	/* -T: OSD telemetry decoded from the log */
	int tfd;
	struct sockaddr_in tdst;
	uint8_t mav_seq;
	uint64_t last_telem;
	int dec_warned;
} bb_t;

static bbdec_t g_dec;           /* the log being received */

/* rec_SSSS_GG.<ext> being recorded -> rec_SSSS_GG.bbl; 0 if none.
 * file / start_us (may be NULL): the recording's name and first frame. */
static int pair_name2(const char *status, char *out, size_t n, char *file, size_t fn,
		      long long *start_us)
{
	char line[512];
	FILE *f = fopen(status, "r");
	if (!f)
		return 0;
	size_t len = fread(line, 1, sizeof line - 1, f);
	fclose(f);
	line[len] = '\0';
	if (strncmp(line, "state=recording", 15) || (line[15] != ' ' && line[15] != '\n'))
		return 0;
	const char *p = strstr(line, " file=rec_");
	if (!p)
		return 0;
	p += 6;
	int s, g, k = 0;
	if (sscanf(p, "rec_%d_%d.%n", &s, &g, &k) != 2 || !k)
		return 0;
	snprintf(out, n, "rec_%04d_%02d.bbl", s, g);
	if (file) {
		size_t i = 0;
		while (p[i] && p[i] != ' ' && p[i] != '\n' && i + 1 < fn) {
			file[i] = p[i];
			i++;
		}
		file[i] = '\0';
	}
	if (start_us) {
		const char *q = strstr(line, " start_us=");
		*start_us = q ? atoll(q + 10) : -1;
	}
	return 1;
}

/* the file rkfpv is recording now, "-" if none */
static void recording_file(const char *status, char *file, size_t fn)
{
	char name[64];
	if (!pair_name2(status, name, sizeof name, file, fn, NULL))
		snprintf(file, fn, "-");
}

static void signal_rkfpv(bb_t *b, int sig, const char *what)
{
	if (!b->pidfile)
		return;
	FILE *f = fopen(b->pidfile, "r");
	int pid = 0;
	if (f) {
		if (fscanf(f, "%d", &pid) != 1)
			pid = 0;
		fclose(f);
	}
	if (pid <= 0 || kill(pid, sig) < 0)
		fprintf(stderr, "bblog: %s: rkfpv not running (%s)\n", what, b->pidfile);
}

static void write_status(bb_t *b)
{
	if (!b->status)
		return;
	char tmp[256];
	snprintf(tmp, sizeof tmp, "%s.tmp", b->status);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return;
	const char *st = b->exiting ? "stopped" : !b->logging ? "idle" : b->headless ? "headless" :
			 b->pending ? "starting" : b->f ? "logging" : "not-saved";
	char off[160] = "";
	int o = 0;
	if (b->have_offset)
		o += snprintf(off + o, sizeof off - (size_t)o, " offset_ms=%.1f", b->last_offset_ms);
	if (b->tfd >= 0 && b->logging) {
		float v;
		int r;
		o += snprintf(off + o, sizeof off - (size_t)o, " frames=%lu corrupt=%lu", g_dec.frames, g_dec.corrupt);
		if (bbd_volts(&g_dec, &v))
			o += snprintf(off + o, sizeof off - (size_t)o, " volts=%.2f", v);
		if (bbd_amps(&g_dec, &v))
			o += snprintf(off + o, sizeof off - (size_t)o, " amps=%.2f mah=%.0f", v, g_dec.mah);
		if (bbd_rssi(&g_dec, &r))
			o += snprintf(off + o, sizeof off - (size_t)o, " rssi=%d", r);
	}
	fprintf(f, "state=%s file=%s log_bytes=%llu bytes=%llu logs=%llu dropped=%llu errors=%llu%s%s%s\n",
		st, b->name[0] ? b->name : "-", (unsigned long long)b->log_bytes,
		(unsigned long long)b->total_bytes, (unsigned long long)b->logs,
		(unsigned long long)b->dropped, (unsigned long long)b->errors, off,
		b->logging && !b->headless && !b->pending && !b->f ? " why=" : "",
		b->logging && !b->headless && !b->pending && !b->f ? b->why : "");
	fclose(f);
	rename(tmp, b->status);
}

static void sync_file(bb_t *b)
{
	if (b->f && (fflush(b->f) || fsync(fileno(b->f)))) {
		fprintf(stderr, "bblog: %s: %s, rest of this log not saved\n", b->name, strerror(errno));
		fclose(b->f);
		b->f = NULL;
		b->why = "write-error";
		b->errors++;
	}
	b->last_sync = now_ms();
}

static void put(bb_t *b, const uint8_t *p, size_t n);
static void resolve(bb_t *b, int final);

/* board time (us) when byte k of the read w[0..n) arrived: the read ended
 * at rx_us with its last byte; earlier bytes were one byte time apart */
static int64_t byte_time(const bb_t *b, size_t k, size_t n)
{
	uint64_t back = (uint64_t)(n - 1 - k) * 10000000u / (uint64_t)b->baud;
	return (int64_t)b->rx_us - (int64_t)back;
}

/* one line per log in rec_SSSS_NN.sync: where the log lies in the video */
static void write_sync(bb_t *b)
{
	if (b->sync_done || !b->f || b->video_start < 0 || !b->name[0])
		return;
	b->sync_done = 1;
	char path[512], line[256];
	size_t l = strlen(b->name);
	if (l < 4)
		return;
	snprintf(path, sizeof path, "%s/%.*s.sync", b->dir, (int)(l - 4), b->name);
	int nlog = 1;
	FILE *f = fopen(path, "r");
	if (f) {
		while (fgets(line, sizeof line, f))
			nlog++;
		fclose(f);
	}
	double hdr_ms = (b->t_hdr - b->video_start) / 1000.0;
	if (b->sp == SP_DONE) {
		b->last_offset_ms = (b->t_first - b->video_start) / 1000.0;
		snprintf(line, sizeof line,
			 "log=%d offset_ms=%.1f video_start_us=%lld frame_us=%lld fc_time_us=%llu "
			 "loop_iteration=%llu header_offset_ms=%.1f baud=%d\n",
			 nlog, b->last_offset_ms, b->video_start, (long long)b->t_first,
			 (unsigned long long)b->fc_time, (unsigned long long)b->loop_it, hdr_ms, b->baud);
	} else {
		/* no first frame understood: only the header's arrival (coarse) */
		b->last_offset_ms = hdr_ms;
		snprintf(line, sizeof line,
			 "log=%d offset_ms=- video_start_us=%lld header_offset_ms=%.1f baud=%d\n",
			 nlog, b->video_start, hdr_ms, b->baud);
	}
	b->have_offset = 1;
	f = fopen(path, "a");
	if (!f) {
		fprintf(stderr, "bblog: %s: %s\n", path, strerror(errno));
		return;
	}
	fputs(line, f);
	fflush(f);
	fsync(fileno(f));
	fclose(f);
	fprintf(stderr, "bblog: sync %s: %s", path, line);
}

/* follow the log from its header to its first frame */
static void sp_feed(bb_t *b, const uint8_t *w, size_t i, size_t n)
{
	for (; i < n && b->sp < SP_DONE; i++) {
		uint8_t c = w[i];
		switch (b->sp) {
		case SP_LINE:
			if (c == 'H')
				b->sp = SP_HLINE;
			else if (c == 'I') {
				b->sp = SP_FIELDS;
				b->sp_nfields = 2;      /* loopIteration, time */
			} else if (c == 'E')
				b->sp = SP_EVTYPE;
			else
				b->sp = SP_FAIL;
			b->sp_field = b->sp_shift = 0;
			b->sp_v = 0;
			break;
		case SP_HLINE:
			if (c == '\n')
				b->sp = SP_LINE;
			break;
		case SP_EVTYPE:
			if (c == 14) {                  /* logging resume: iteration, time */
				b->sp = SP_FIELDS;
				b->sp_nfields = 2;
			} else if (c == 0) {            /* sync beep: time */
				b->sp = SP_FIELDS;
				b->sp_nfields = 1;
			} else
				b->sp = SP_FAIL;
			break;
		case SP_FIELDS:
			b->sp_v |= (uint64_t)(c & 0x7f) << b->sp_shift;
			if (c & 0x80) {
				b->sp_shift += 7;
				if (b->sp_shift > 56)
					b->sp = SP_FAIL;
				break;
			}
			if (b->sp_nfields == 2 && b->sp_field == 0)
				b->loop_it = b->sp_v;
			else {
				b->fc_time = b->sp_v;
				b->t_first = byte_time(b, i, n);
				b->sp = SP_DONE;
			}
			b->sp_field++;
			b->sp_v = 0;
			b->sp_shift = 0;
			break;
		}
	}
	if (b->sp == SP_DONE && !b->pending)
		write_sync(b);
}

/* ---- -T: MAVLink v1 to rkfpv's telemetry port -------------------------- */

static uint16_t crc_acc(uint8_t c, uint16_t crc)
{
	uint8_t t = c ^ (uint8_t)(crc & 0xff);
	t ^= (uint8_t)(t << 4);
	return (uint16_t)((crc >> 8) ^ ((uint16_t)t << 8) ^ ((uint16_t)t << 3) ^ (t >> 4));
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

/* appends one frame from system 1, component 1 (the flight controller) */
static size_t mav_pack(bb_t *b, uint8_t *out, uint8_t id, uint8_t crc_extra, const uint8_t *pl, uint8_t len)
{
	out[0] = 0xFE;
	out[1] = len;
	out[2] = b->mav_seq++;
	out[3] = 1;
	out[4] = 1;
	out[5] = id;
	memcpy(out + 6, pl, len);
	uint16_t crc = 0xFFFF;
	for (size_t i = 1; i < 6u + len; i++)
		crc = crc_acc(out[i], crc);
	crc = crc_acc(crc_extra, crc);
	put16(out + 6 + len, crc);
	return 8u + len;
}

/* Betaflight flightModeFlags -> the ArduCopter mode numbers Betaflight's
 * own MAVLink telemetry reports (ANGLE / HORIZON: STABILIZE, else ACRO,
 * GPS rescue: RTL), so the OSD names them the same way */
static uint32_t bf_mode(uint32_t f)
{
	if (f & (1u << 11))
		return 6;
	return (f & 3u) ? 0 : 1;
}

static int16_t centi(float x) { return (int16_t)(x * 100.0f + (x < 0 ? -0.5f : 0.5f)); }

static void send_telem(bb_t *b, int armed)
{
	if (b->tfd < 0)
		return;
	uint8_t buf[256], pl[64];
	size_t n = 0;
	uint32_t modes = 0;
	bbd_modes(&g_dec, &modes);

	memset(pl, 0, sizeof pl);                       /* HEARTBEAT */
	put32(pl, bf_mode(modes));
	pl[4] = 2;                                      /* MAV_TYPE_QUADROTOR */
	pl[5] = 0;                                      /* MAV_AUTOPILOT_GENERIC (as Betaflight) */
	pl[6] = (uint8_t)(1 | (armed ? 0x80 : 0));      /* custom mode, armed */
	pl[7] = armed ? 4 : 3;                          /* ACTIVE / STANDBY */
	pl[8] = 3;
	n += mav_pack(b, buf + n, 0, 50, pl, 9);

	float v = 0, a = 0;
	int hv = bbd_volts(&g_dec, &v), ha = bbd_amps(&g_dec, &a), r;
	if (armed && (hv || ha)) {                      /* SYS_STATUS */
		memset(pl, 0, sizeof pl);
		put16(pl + 14, hv ? (uint16_t)(v * 1000.0f + 0.5f) : 0xFFFF);
		put16(pl + 16, (uint16_t)(ha ? centi(a) : -1));
		pl[30] = (uint8_t)-1;                   /* remaining: unknown */
		n += mav_pack(b, buf + n, 1, 124, pl, 31);
	}
	if (armed && ha) {                              /* BATTERY_STATUS: mAh */
		memset(pl, 0, sizeof pl);
		put32(pl, (uint32_t)(int32_t)(g_dec.mah + 0.5));
		put32(pl + 4, (uint32_t)-1);
		for (int i = 0; i < 10; i++)
			put16(pl + 10 + 2 * i, 0xFFFF);
		put16(pl + 30, (uint16_t)centi(a));
		pl[35] = (uint8_t)-1;
		n += mav_pack(b, buf + n, 147, 154, pl, 36);
	}
	if (armed && bbd_rssi(&g_dec, &r)) {            /* RC_CHANNELS: rssi only */
		memset(pl, 0, sizeof pl);
		for (int i = 0; i < 18; i++)
			put16(pl + 4 + 2 * i, 0xFFFF);
		int m = r < 0 ? 0 : r > 1023 ? 1023 : r;
		pl[41] = (uint8_t)(m * 254 / 1023);
		n += mav_pack(b, buf + n, 65, 118, pl, 42);
	}
	float g[3];
	if (armed && bbd_acc_peak(&g_dec, g)) {         /* SCALED_IMU: peak acc, mG */
		memset(pl, 0, sizeof pl);
		put32(pl, (uint32_t)now_ms());
		for (int i = 0; i < 3; i++) {
			float mg = g[i] * 1000.0f;
			mg = mg > 32767 ? 32767 : mg < -32767 ? -32767 : mg;
			put16(pl + 4 + 2 * i, (uint16_t)(int16_t)(mg + (mg < 0 ? -0.5f : 0.5f)));
		}
		n += mav_pack(b, buf + n, 26, 170, pl, 22);
	}
	sendto(b->tfd, buf, n, 0, (struct sockaddr *)&b->tdst, sizeof b->tdst);
	b->last_telem = now_ms();
}

static void log_end(bb_t *b, const char *how)
{
	if (!b->logging)
		return;
	put(b, b->hold, b->hold_len);
	b->hold_len = 0;
	/* a log shorter than rkfpv's file switch (a quick arm / disarm): wait
	 * for the new file here, at most what is left of PEND_MS (the FC sends
	 * nothing after a disarm, so the UART can wait too) */
	while (b->pending) {
		resolve(b, g_quit || now_ms() - b->pend_since >= PEND_MS);
		if (b->pending)
			usleep(20000);
	}
	write_sync(b);
	if (b->headless) {
		fprintf(stderr, "bblog: data without a header ended (%s), %llu bytes not saved\n",
			how, (unsigned long long)b->log_bytes);
	} else if (b->f) {
		sync_file(b);
		if (b->f) {
			fclose(b->f);
			b->f = NULL;
		}
		fprintf(stderr, "bblog: log %llu ended (%s): %s, %llu bytes\n",
			(unsigned long long)b->logs, how, b->name, (unsigned long long)b->log_bytes);
	} else
		fprintf(stderr, "bblog: log %llu ended (%s), not saved (%s), %llu bytes\n",
			(unsigned long long)b->logs, how, b->why, (unsigned long long)b->log_bytes);
	int headless = b->headless;
	b->logging = 0;
	b->headless = 0;
	b->nh_since = 0;
	b->want_nul = 0;
	if (b->tfd >= 0 && !headless) {
		if (g_dec.frames)
			send_telem(b, 0);       /* disarmed: the OSD's flight timer stops */
		fprintf(stderr, "bblog: log %llu decoded: %lu frames, %lu corrupt%s%s\n",
			(unsigned long long)b->logs, g_dec.frames, g_dec.corrupt,
			g_dec.unsupported ? ", stopped: " : "", g_dec.unsupported ? g_dec.why : "");
	}
	if (!b->exiting)                /* bblog going away is not a disarm */
		signal_rkfpv(b, SIGRTMIN + 1, "disarm");
	write_status(b);
}

/* Data outside a log: steady data is a log whose header we missed, so the
 * FC is armed (see the top of this file). n new bytes, none a header. */
static void headless_check(bb_t *b, size_t n)
{
	uint64_t now = now_ms();
	if (!b->nh_since || now - b->nh_last >= HEADLESS_GAP_MS) {
		b->nh_since = now;
		b->nh_bytes = 0;
	}
	b->nh_last = now;
	b->nh_bytes += n;
	if (!b->pidfile || now - b->nh_since < HEADLESS_MS || b->nh_bytes < HEADLESS_BYTES)
		return;
	b->logging = 1;
	b->headless = 1;
	b->log_bytes = 0;
	b->f = NULL;
	b->pending = 0;
	b->name[0] = '\0';
	b->sp = SP_FAIL;                /* no first frame to sync on */
	b->sync_done = 1;
	b->want_nul = 0;
	fprintf(stderr, "bblog: %llu bytes in %llu ms without a header (bblog or the UART started "
		"mid-flight, or a resumed log): FC armed, not saved\n",
		(unsigned long long)b->nh_bytes, (unsigned long long)(now - b->nh_since));
	signal_rkfpv(b, SIGRTMIN, "arm");
	write_status(b);
}

static void open_log(bb_t *b)
{
	char path[512];
	if (!b->dir) {                  /* -o -: never write (log_start stops sooner) */
		b->f = NULL;
		b->why = "no-card";
		return;
	}
	snprintf(path, sizeof path, "%s/%s", b->dir, b->name);
	b->f = fopen(path, "ab");
	if (!b->f) {
		fprintf(stderr, "bblog: %s: %s\n", path, strerror(errno));
		b->why = "open-error";
		b->errors++;
	} else {
		setvbuf(b->f, NULL, _IOFBF, 32768);
		fprintf(stderr, "bblog: log %llu started -> %s\n", (unsigned long long)b->logs, b->name);
	}
	b->last_sync = now_ms();
}

static void log_start(bb_t *b, int64_t t_hdr)
{
	b->logging = 1;
	b->log_bytes = 0;
	b->logs++;
	b->f = NULL;
	b->sp = SP_LINE;
	b->sync_done = 0;
	b->t_hdr = t_hdr;
	b->t_first = -1;
	b->video_start = -1;
	bbd_init(&g_dec, NULL, NULL);
	b->dec_warned = 0;
	if (!b->dir) {
		/* no card: no file to wait for; decode only (put) */
		b->name[0] = '\0';
		b->why = "no-card";
		signal_rkfpv(b, SIGRTMIN, "arm");
		fprintf(stderr, "bblog: log %llu started, no card: decoded only, not saved\n",
			(unsigned long long)b->logs);
		write_status(b);
		return;
	}
	if (b->dvr_status && b->pidfile) {
		/* arm: rkfpv starts a new file; hold the bytes until it exists */
		recording_file(b->dvr_status, b->prev_file, sizeof b->prev_file);
		b->name[0] = '\0';
		b->pending = 1;
		b->pend_len = 0;
		b->pend_since = now_ms();
		signal_rkfpv(b, SIGRTMIN, "arm");
		fprintf(stderr, "bblog: log %llu started (armed), waiting for the new recording\n",
			(unsigned long long)b->logs);
		write_status(b);
		return;
	}
	if (!b->dvr_status) {
		snprintf(b->name, sizeof b->name, "log_%03d.bbl", b->seq++);
	} else if (!pair_name2(b->dvr_status, b->name, sizeof b->name, NULL, 0, &b->video_start)) {
		b->name[0] = '\0';
		b->why = "dvr-not-recording";
		fprintf(stderr, "bblog: log %llu started, DVR not recording: not saved\n",
			(unsigned long long)b->logs);
		write_status(b);
		return;
	}
	open_log(b);
	write_status(b);
}

/* pending: name the log once rkfpv's new file shows in dvr.status; final
 * (log over, buffer full, or PEND_MS passed): take what is recording now */
static void resolve(bb_t *b, int final)
{
	char name[64], file[64];
	long long st = -1;
	int rec = pair_name2(b->dvr_status, name, sizeof name, file, sizeof file, &st);
	int fresh = rec && strcmp(file, b->prev_file);
	if (!fresh && !final && now_ms() - b->pend_since < PEND_MS)
		return;
	b->pending = 0;
	if (rec) {
		snprintf(b->name, sizeof b->name, "%s", name);
		b->video_start = st;
		if (!fresh)
			fprintf(stderr, "bblog: no new recording within %d ms, log goes to %s\n", PEND_MS, name);
		open_log(b);
	} else {
		b->name[0] = '\0';
		b->why = "dvr-not-recording";
		fprintf(stderr, "bblog: log %llu: DVR not recording, not saved\n",
			(unsigned long long)b->logs);
	}
	if (b->f && b->pend_len && fwrite(b->pend, 1, b->pend_len, b->f) != b->pend_len) {
		fprintf(stderr, "bblog: %s: %s, rest of this log not saved\n", b->name, strerror(errno));
		fclose(b->f);
		b->f = NULL;
		b->why = "write-error";
		b->errors++;
	}
	b->pend_len = 0;
	free(b->pend);                  /* 384 KB back until the next arm */
	b->pend = NULL;
	if (b->sp == SP_DONE)
		write_sync(b);
	write_status(b);
}

static void put(bb_t *b, const uint8_t *p, size_t n)
{
	if (!n)
		return;
	if (b->headless) {              /* not decodable without its header */
		b->log_bytes += n;
		b->dropped += n;
		return;
	}
	if (b->tfd >= 0) {
		bbd_feed(&g_dec, p, n);
		if (g_dec.unsupported && !b->dec_warned) {
			b->dec_warned = 1;
			fprintf(stderr, "bblog: log %llu: no OSD telemetry from it: %s\n",
				(unsigned long long)b->logs, g_dec.why);
		}
	}
	b->log_bytes += n;
	b->total_bytes += n;
	if (b->pending) {
		if (!b->pend)
			b->pend = malloc(PEND_MAX);
		if (b->pend && b->pend_len + n <= PEND_MAX) {
			memcpy(b->pend + b->pend_len, p, n);
			b->pend_len += n;
			return;
		}
		resolve(b, 1);                  /* full: name it now */
	}
	if (b->f && fwrite(p, 1, n, b->f) != n) {
		fprintf(stderr, "bblog: %s: %s, rest of this log not saved\n", b->name, strerror(errno));
		fclose(b->f);
		b->f = NULL;
		b->why = "write-error";
		b->errors++;
	}
}

/* first match of m (len ml) in w[from..n) that ends after byte `after` */
static long find(const uint8_t *w, size_t n, size_t from, const char *m, size_t ml, size_t after)
{
	for (size_t i = from; i + ml <= n; i++)
		if (i + ml > after && w[i] == (uint8_t)m[0] && !memcmp(w + i, m, ml))
			return (long)i;
	return -1;
}

/* w = TAIL bytes already handled + the new bytes from index t */
static void process(bb_t *b, uint8_t *w, size_t n, size_t t)
{
	size_t pos = t - b->hold_len;   /* first byte not yet written / dropped */
	b->hold_len = 0;
	if (b->logging && b->sp < SP_DONE)
		sp_feed(b, w, t, n);
	size_t from = 0;        /* markers are searched from here ... */
	size_t after = t;       /* ... and must end in the new bytes */
	if (b->want_nul && pos < n) {
		b->want_nul = 0;
		if (w[pos] == 0)
			put(b, w + pos++, 1);
		log_end(b, "end marker");
		from = after = pos;
	}
	while (pos < n) {
		if (!b->logging) {
			long h = find(w, n, from, HDR, HDR_LEN, after);
			if (h < 0) {
				b->dropped += n - pos;
				headless_check(b, n - pos);
				pos = n;
				break;
			}
			/* a header that began in the tail: those bytes were counted
			 * as dropped, but are still in w, so they are saved */
			if ((size_t)h >= pos)
				b->dropped += (size_t)h - pos;
			else
				b->dropped -= b->dropped < pos - (size_t)h ? b->dropped : pos - (size_t)h;
			log_start(b, byte_time(b, (size_t)h, n));
			sp_feed(b, w, (size_t)h, n);
			pos = (size_t)h;
			from = (size_t)h + 1;
			after = from;
			continue;
		}
		long e = find(w, n, from, END, END_LEN, after);
		long h = find(w, n, from, HDR, HDR_LEN, after);
		if (e >= 0 && (h < 0 || e < h)) {
			size_t stop = (size_t)e + END_LEN;
			if (stop < pos)
				stop = pos;
			put(b, w + pos, stop - pos);
			pos = stop;
			if (pos == n) {         /* NUL comes with the next read */
				b->want_nul = 1;
				break;
			}
			if (w[pos] == 0)
				put(b, w + pos++, 1);
			log_end(b, "end marker");
			from = after = pos;
		} else if (h >= 0) {
			/* a new header without an end: FC rebooted or the end was lost */
			put(b, w + pos, (size_t)h - pos);
			log_end(b, "new header");
			pos = (size_t)h;
			from = after = pos;
		} else {
			size_t safe = n > TAIL ? n - TAIL : 0;
			if (safe < pos)
				safe = pos;
			put(b, w + pos, safe - pos);
			memcpy(b->hold, w + safe, n - safe);
			b->hold_len = n - safe;
			pos = n;
		}
	}
}

static void usage(const char *p)
{
	fprintf(stderr,
		"usage: %s [-d dev] [-b baud] [-o dir] [-s dvr_status|-] [-S status] [-P pidfile] [-T port]\n"
		"          [-t ms] [-n logs]\n"
		"  -d dev       flight-controller blackbox UART     (/dev/ttyS4)\n"
		"  -b baud      115200 .. 2000000                    (1500000)\n"
		"  -o dir       where the .bbl files go              (/mnt/dvr)\n"
		"               '-': no card, save nothing (decode for -T only)\n"
		"  -s file      rkfpv's DVR status, names the files  (/tmp/dvr.status)\n"
		"               '-': no DVR, log_001.bbl, log_002.bbl, ...\n"
		"  -S file      own status, key=value                (/tmp/bblog.status)\n"
		"  -P file      rkfpv's pid file: a log start (arm) starts a new\n"
		"               recording, signalled to rkfpv; .sync written      (off)\n"
		"  -T port      decode the log, MAVLink telemetry for the OSD\n"
		"               to 127.0.0.1:port (rkfpv: 14560)                  (off)\n"
		"  -t ms        silence that ends a log              (2000)\n"
		"  -n logs      exit after this many logs, 0 = never (0)\n", p);
}

int main(int argc, char **argv)
{
	const char *dev = "/dev/ttyS4";
	int baud = 1500000, idle_ms = 2000, max_logs = 0, opt;
	bb_t b;
	memset(&b, 0, sizeof b);
	b.dir = "/mnt/dvr";
	b.dvr_status = "/tmp/dvr.status";
	b.status = "/tmp/bblog.status";
	b.seq = 1;
	b.tfd = -1;
	int tport = 0;
	while ((opt = getopt(argc, argv, "d:b:o:s:S:P:T:t:n:h")) != -1) {
		switch (opt) {
		case 'd': dev = optarg; break;
		case 'b': baud = atoi(optarg); break;
		case 'o': b.dir = strcmp(optarg, "-") ? optarg : NULL; break;
		case 's': b.dvr_status = strcmp(optarg, "-") ? optarg : NULL; break;
		case 'S': b.status = *optarg ? optarg : NULL; break;
		case 'P': b.pidfile = *optarg ? optarg : NULL; break;
		case 'T': tport = atoi(optarg); break;
		case 't': idle_ms = atoi(optarg); break;
		case 'n': max_logs = atoi(optarg); break;
		default: usage(argv[0]); return 2;
		}
	}
	if (idle_ms < 100)
		idle_ms = 100;
	b.baud = baud > 0 ? baud : 1500000;

	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	if (tport > 0 && tport < 65536) {
		b.tfd = socket(AF_INET, SOCK_DGRAM, 0);
		b.tdst.sin_family = AF_INET;
		b.tdst.sin_port = htons((uint16_t)tport);
		b.tdst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (b.tfd >= 0)
			fprintf(stderr, "bblog: OSD telemetry from the log -> udp 127.0.0.1:%d\n", tport);
	}

	int fd = serial_open(dev, baud, O_RDONLY | O_NONBLOCK);
	if (fd < 0)
		return 1;
	if (b.dir)
		fprintf(stderr, "bblog: %s @ %d -> %s (%s)\n", dev, baud, b.dir,
			b.dvr_status ? "named after the recording" : "log_NNN.bbl");
	else
		fprintf(stderr, "bblog: %s @ %d, no card: logs not saved%s\n", dev, baud,
			b.tfd >= 0 ? ", decoded for the OSD" : "");
	write_status(&b);

	static uint8_t w[TAIL + CHUNK];
	size_t tail = 0;
	uint64_t last_status = now_ms();
	b.last_rx = now_ms();
	while (!g_quit) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		int r = poll(&p, 1, b.pending ? 20 : 200);
		uint64_t now = now_ms();
		if (r > 0 && (p.revents & POLLIN)) {
			ssize_t n = read(fd, w + tail, CHUNK);
			if (n > 0) {
				b.last_rx = now;
				b.rx_us = now_us();
				process(&b, w, tail + (size_t)n, tail);
				size_t all = tail + (size_t)n;
				tail = all < TAIL ? all : TAIL;
				memmove(w, w + all - tail, tail);
			} else if (n < 0 && errno != EAGAIN && errno != EINTR) {
				perror("read");
				break;
			} else if (n == 0) {
				usleep(50000);  /* pty with no writer: hangup, not data */
			}
		} else if (r > 0 && (p.revents & (POLLHUP | POLLERR))) {
			usleep(50000);
		}
		if (b.pending)
			resolve(&b, 0);
		/* a log that is running and being decoded = armed */
		if (b.logging && !b.headless && b.tfd >= 0 && g_dec.frames && now - b.last_telem >= 200)
			send_telem(&b, 1);
		if (b.logging && now - b.last_rx >= (uint64_t)idle_ms)
			log_end(&b, "timeout");
		if (b.logging && b.f && now - b.last_sync >= 2000)
			sync_file(&b);
		if (now - last_status >= 1000) {
			write_status(&b);
			last_status = now;
		}
		if (max_logs && !b.logging && b.logs >= (uint64_t)max_logs)
			break;
	}
	b.exiting = 1;
	log_end(&b, "exit");
	write_status(&b);
	close(fd);
	return 0;
}
