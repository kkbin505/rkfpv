/* The DVR's control loop, shared by rkfpv and rkcam: see dvr_run.h. Moved
 * out of rkfpv's main.c unchanged in behaviour. */
#include "dvr_run.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define TELEM_FRESH_MS 3000             /* telemetry older than this: unknown */
#define ARM_GRACE_US 2000000            /* telemetry armed, bblog idle: wait for its log */

static volatile sig_atomic_t g_dvr_cmd;   /* 1 start, 2 stop */
/* bblog's arm events: every arm bumps g_bb_arms; g_bb_state is the last
 * event (1 armed, 2 disarmed), so a disarm + arm (one log ending at the next
 * header) and an arm + disarm (a very short log) are both kept in order */
static volatile sig_atomic_t g_bb_arms, g_bb_disarms, g_bb_state;

int dvr_run_signal(int sig)
{
	if (sig == SIGUSR1)
		g_dvr_cmd = 1;
	else if (sig == SIGUSR2)
		g_dvr_cmd = 2;
	else if (sig == SIGRTMIN) {
		g_bb_arms++;
		g_bb_state = 1;
	} else if (sig == SIGRTMIN + 1) {
		g_bb_disarms++;
		g_bb_state = 2;
	} else
		return 0;
	return 1;
}

int dvr_run_is_mountpoint(const char *dir)
{
	char parent[160];
	struct stat a, b;
	snprintf(parent, sizeof parent, "%s/..", dir);
	if (stat(dir, &a) || stat(parent, &b) || !S_ISDIR(a.st_mode))
		return 0;
	return a.st_dev != b.st_dev;
}

int dvr_run_wanted(const rkfpv_config_t *c, const char **off)
{
	struct stat st;
	if (!c->dvr) {
		*off = "disabled";
		fprintf(stderr, "dvr: disabled (dvr = 0)\n");
		return 0;
	}
	if (c->dvr_need_mount ? !dvr_run_is_mountpoint(c->dvr_dir)
			      : stat(c->dvr_dir, &st) || !S_ISDIR(st.st_mode)) {
		*off = "no-card";
		fprintf(stderr, "dvr: %s is not a mounted partition, recording disabled\n", c->dvr_dir);
		return 0;
	}
	*off = "off";
	return 1;
}

dvr_t *dvr_run_make(const rkfpv_config_t *c, const dvr_writer *w, int width, int height,
		    int fps, int kbps)
{
	dvr_config dc;
	memset(&dc, 0, sizeof dc);
	snprintf(dc.dir, sizeof dc.dir, "%s", c->dvr_dir);
	dc.segment_s = c->dvr_segment;
	dc.min_free_mb = c->dvr_min_free;
	dc.overwrite = c->dvr_overwrite;
	dc.ts = c->dvr_ts;
	dc.ring_bytes = (size_t)c->dvr_buffer_kb * 1024;
	dc.stream = (dvr_stream_info){ width, height, fps, kbps, c->dvr_ts };
	return dvr_create(&dc, w, 1);
}

static void write_status(dvr_run_t *r)
{
	char line[300];
	dvr_run_state(r, line, sizeof line);
	FILE *f = fopen(DVR_STATUS ".tmp", "w");
	if (!f)
		return;
	fprintf(f, "%s\n", line);
	fclose(f);
	rename(DVR_STATUS ".tmp", DVR_STATUS);
}

/* bblog's state (its status file, rewritten every second): 1 inside a log
 * (the FC is armed), 0 idle, -1 unknown (not running, stale, stopping) */
static int bblog_state(void)
{
	struct stat st;
	if (stat(BBLOG_STATUS, &st) || time(NULL) - st.st_mtime > 2)
		return -1;
	FILE *f = fopen(BBLOG_STATUS, "r");
	if (!f)
		return -1;
	char s[24] = "";
	int n = fscanf(f, "state=%23s", s);
	fclose(f);
	if (n != 1)
		return -1;
	if (!strcmp(s, "idle"))
		return 0;
	if (!strcmp(s, "logging") || !strcmp(s, "starting") || !strcmp(s, "not-saved") ||
	    !strcmp(s, "headless"))
		return 1;
	return -1;
}

static uint64_t mono_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

void dvr_run_begin(dvr_run_t *r, const rkfpv_config_t *c, dvr_t *dvr, const char *off)
{
	memset(r, 0, sizeof *r);
	r->dvr = dvr;
	r->off = off ? off : "off";
	r->trigger = c->dvr_trigger;
	r->arm_tail = c->dvr_arm_tail;
	r->blackbox = c->blackbox;
	r->idle = c->dvr_idle;
	r->bbst = -1;
	/* bb_*_seen from 0: an arm bblog sent while we were starting is not lost */
	if (dvr) {
		if (c->dvr_idle)
			fprintf(stderr, "dvr: board on a PC: not recording (dvr_usb = 0), 'fpv dvr start' records\n");
		else if (!c->dvr_trigger)
			dvr_start(dvr);
		else
			fprintf(stderr, "dvr: dvr_trigger = arm, waiting for the flight controller to arm\n");
	}
	write_status(r);
	r->t_status = mono_us();
}

void dvr_run_poll(dvr_run_t *r, const osd_run_t *orun, uint64_t now)
{
	dvr_t *dvr = r->dvr;
	int ev = 0;                     /* 1 arm, 2 disarm */
	const char *why = "";
	int telem_open = orun && orun->telem_fd >= 0;
	int tel = -1;                   /* telemetry armed flag, -1 none / stale */
	if (telem_open && orun->telem.have_hb && now / 1000 - orun->telem.last_ms < TELEM_FRESH_MS)
		tel = orun->telem.armed;
	if (tel != 1 || r->armed)
		r->tel_armed_since = 0;
	else if (!r->tel_armed_since)
		r->tel_armed_since = now;
	if (r->blackbox && now - r->t_arm_poll >= 1000000u) {
		r->t_arm_poll = now;
		r->bbst = bblog_state();
		r->bb_in_log_polls = r->bbst == 1 && !r->armed ? r->bb_in_log_polls + 1 : 0;
		r->bb_idle_polls = r->bbst != 1 && r->armed ? r->bb_idle_polls + 1 : 0;
		r->arm_polls++;
	}
	if (g_bb_arms != r->bb_arms_seen) {
		r->bb_arms_seen = g_bb_arms;
		ev = 1;
		why = "blackbox log started";
	} else if (g_bb_disarms != r->bb_disarms_seen) {
		r->bb_disarms_seen = g_bb_disarms;
		/* a log that ended at the next header (disarm + arm) is no disarm;
		 * nor is a log end while the telemetry still says armed */
		if (g_bb_state == 2 && r->armed && tel != 1) {
			ev = 2;
			why = "blackbox log ended";
		}
	} else if (r->blackbox) {
		if (!r->armed && r->bbst == 1 && r->bb_in_log_polls >= (r->arm_polls == 1 ? 1 : 2)) {
			/* (re)started in the middle of a log: the arm signal came
			 * before us. Twice in a row (once at the start): a log just
			 * starting has signalled us already. */
			ev = 1;
			why = "bblog is in a log";
		} else if (!r->armed && r->trigger && tel == 1 && r->bbst != 1 &&
			   (r->bbst < 0 || now - r->tel_armed_since >= ARM_GRACE_US)) {
			ev = 1;
			why = r->bbst < 0 ? "telemetry (bblog not running)" : "telemetry (no blackbox log)";
		} else if (r->armed && r->bbst != 1 && tel != 1 &&
			   ((r->bbst == 0 && r->bb_idle_polls >= 2) || (r->bbst < 0 && tel == 0))) {
			/* unknown (bblog gone, no telemetry): stay armed, record */
			ev = 2;
			why = r->bbst == 0 ? "bblog idle" : "telemetry (bblog not running)";
		}
	} else if (r->trigger && telem_open && orun->telem.armed != r->armed) {
		ev = orun->telem.armed ? 1 : 2;
		why = "telemetry";
	}
	if (ev == 1) {
		r->armed = 1;
		r->stop_at = 0;
		r->bb_in_log_polls = 0;
		if (dvr) {
			/* on a PC (dvr_idle) an arm splits a recording started by
			 * hand, but does not start one */
			dvr_arm(dvr, r->trigger && !r->idle);
			fprintf(stderr, "dvr: armed (%s): %s\n", why, dvr_recording(dvr) ?
				"new file from the next keyframe" : "DVR stopped, nothing recorded");
		}
	} else if (ev == 2) {
		r->armed = 0;
		r->bb_idle_polls = 0;
		dvr_disarm(dvr);
		if (dvr && r->trigger && dvr_recording(dvr)) {
			r->stop_at = mono_us() + (uint64_t)r->arm_tail * 1000000u;
			if (!r->stop_at)
				r->stop_at = 1;
			fprintf(stderr, "dvr: disarmed (%s): recording stops in %d s\n", why, r->arm_tail);
		} else if (dvr)
			fprintf(stderr, "dvr: disarmed (%s)\n", why);
	}
	if (r->stop_at && mono_us() >= r->stop_at) {
		r->stop_at = 0;
		if (!r->armed)
			dvr_stop(dvr);
	}
	/* a new file: tell bblog its name and first frame at once */
	if (dvr && dvr_files_opened(dvr) != r->opened) {
		r->opened = dvr_files_opened(dvr);
		write_status(r);
		r->t_status = now;
	}
	if (g_dvr_cmd) {
		int c = g_dvr_cmd;
		g_dvr_cmd = 0;
		if (!dvr)
			fprintf(stderr, "dvr: %s requested, but DVR is %s\n", c == 1 ? "start" : "stop", r->off);
		else if (c == 1)
			dvr_start(dvr);
		else
			dvr_stop(dvr);
	}
	if (now - r->t_status >= 1000000u) {
		write_status(r);
		r->t_status = now;
	}
}

void dvr_run_reload(dvr_run_t *r, const rkfpv_config_t *n, int telem_open)
{
	dvr_t *dvr = r->dvr;
	dvr_reconfig(dvr, n->dvr_segment, n->dvr_min_free, n->dvr_overwrite, n->dvr_ts);
	if (dvr && n->dvr_trigger != r->trigger) {
		/* always -> arm: record only while armed from now on */
		if (n->dvr_trigger && !r->armed)
			dvr_stop(dvr);
		else if (!n->dvr_trigger && !dvr_recording(dvr) && !r->idle)
			dvr_start(dvr);
		r->stop_at = 0;
	}
	if (n->dvr_trigger && !telem_open)
		fprintf(stderr, "reload: dvr_trigger = arm from telemetry needs a restart\n");
	r->trigger = n->dvr_trigger;
	r->arm_tail = n->dvr_arm_tail;
	r->blackbox = n->blackbox;
}

void dvr_run_rec_label(dvr_run_t *r, char *buf, size_t n)
{
	char ds[300];
	buf[0] = '\0';
	if (!r->dvr)
		return;
	dvr_status(r->dvr, ds, sizeof ds);
	if (strstr(ds, "state=recording"))
		snprintf(buf, n, "REC");
	else if (strstr(ds, "state=full"))
		snprintf(buf, n, "CARD FULL");
}

void dvr_run_state(dvr_run_t *r, char *buf, size_t n)
{
	if (r->dvr)
		dvr_status(r->dvr, buf, n);
	else
		snprintf(buf, n, "state=%s", r->off);
}

void dvr_run_end(dvr_run_t *r)
{
	r->dvr = NULL;
	r->off = "off";
	write_status(r);
}
