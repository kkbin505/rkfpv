/* The OSD's running part, shared by rkfpv and rkcam (see osd_run.h). */
#include "osd_run.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define UPLINK_STATUS "/tmp/wfb_uplink.status"
#define SOC_TEMP "/sys/class/thermal/thermal_zone0/temp"   /* SoC sensor, m°C */

/* SoC temperature in whole degrees C; 0 if there is no sensor. Kept open
 * and re-read with pread: one syscall, no process, once per second. */
static int read_soc_temp(int *c)
{
	static int fd = -2;
	if (fd == -2)
		fd = open(SOC_TEMP, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	char b[16];
	ssize_t n = pread(fd, b, sizeof b - 1, 0);
	if (n <= 0)
		return 0;
	b[n] = 0;
	long mc = strtol(b, NULL, 10);
	*c = (int)((mc + (mc < 0 ? -500 : 500)) / 1000);
	return mc > -40000 && mc < 150000;
}

/* air-side wfb_rx (uplink from the ground station), see wfb.sh */
static int read_uplink(int *rssi, int *lq)
{
	struct stat st;
	if (stat(UPLINK_STATUS, &st) || time(NULL) - st.st_mtime > 3)
		return 0;
	FILE *f = fopen(UPLINK_STATUS, "r");
	if (!f)
		return 0;
	char rs[16] = "";
	int uniq = 0, lost = 0;
	int n = fscanf(f, "rssi=%15s uniq=%d lost=%d", rs, &uniq, &lost);
	fclose(f);
	if (n != 3 || uniq + lost == 0 || !strcmp(rs, "none"))
		return 0;
	*rssi = atoi(rs);
	*lq = uniq * 100 / (uniq + lost);
	return 1;
}

void osd_run_open(osd_run_t *r, int osd_on, int telem_needed, int ext_port, int ext_ttl_ms,
		  uint64_t now_us)
{
	memset(r, 0, sizeof *r);
	r->telem_fd = r->ext_fd = -1;
	r->fps_x10 = -1;
	r->t_osd = now_us;
	r->ext_ttl_ms = ext_ttl_ms;
	telem_init(&r->telem);
	osd_ext_init(&r->ext);
	if (osd_on || telem_needed) {
		r->telem_fd = telem_open(OSD_TELEM_PORT);
		if (r->telem_fd < 0)
			fprintf(stderr, "osd: cannot listen on udp %d for telemetry\n", OSD_TELEM_PORT);
	}
	if (ext_port && osd_on) {
		r->ext_fd = osd_ext_open(ext_port);
		if (r->ext_fd < 0)
			fprintf(stderr, "osd: cannot listen on 127.0.0.1:%d for external shapes\n", ext_port);
		else
			fprintf(stderr, "osd: external shapes on 127.0.0.1:%d (ttl %d ms)\n",
				ext_port, ext_ttl_ms);
	} else if (ext_port)
		fprintf(stderr, "osd: osd_ext_port needs osd = 1\n");
}

void osd_run_close(osd_run_t *r)
{
	if (r->telem_fd >= 0)
		close(r->telem_fd);
	if (r->ext_fd >= 0)
		close(r->ext_fd);
	r->telem_fd = r->ext_fd = -1;
}

void osd_run_poll(osd_run_t *r, uint64_t now_us)
{
	if (r->telem_fd >= 0)
		telem_poll(&r->telem, r->telem_fd, now_us / 1000);
	if (r->ext_fd >= 0 && osd_ext_poll(&r->ext, r->ext_fd, now_us / 1000))
		r->ext_dirty = 1;
}

/* periodic redraw, or soon after new external shapes (tracking boxes would
 * lag up to a whole period otherwise) */
int osd_run_due(osd_run_t *r, uint64_t now_us)
{
	uint64_t since = now_us - r->t_osd;
	if (since >= OSD_PERIOD_US || (r->ext_dirty && since >= OSD_EXT_MIN_US)) {
		r->ext_dirty = 0;
		return 1;
	}
	return 0;
}

void osd_run_view(osd_run_t *r, osd_view_t *v, const char *rec, unsigned long frames,
		  uint64_t now_us, int w, int h, const osd_pos_t *pos)
{
	uint64_t now_ms = now_us / 1000;
	if (now_ms - r->temp_ms >= 1000) {
		r->temp_ok = read_soc_temp(&r->temp_c);
		r->temp_ms = now_ms;
		/* link frame rate over the last second */
		if (r->fps_t0 && now_ms > r->fps_t0)
			r->fps_x10 = (int)((frames - r->fps_n0) * 10000ULL / (now_ms - r->fps_t0));
		r->fps_n0 = frames;
		r->fps_t0 = now_ms;
	}
	osd_view_t n = { &r->telem, rec, 0, 0, 0, now_ms, r->temp_ok, r->temp_c,
			 &r->ext, r->ext_ttl_ms, w, h, r->fps_x10, pos, NULL, NULL };
	*v = n;
}

uint64_t osd_run_draw(osd_t *o, const osd_view_t *base, uint64_t (*clock_us)(void))
{
	if (!o)
		return 0;
	uint64_t t0 = clock_us();
	osd_view_t v = *base;
	v.ul_ok = read_uplink(&v.ul_rssi, &v.ul_lq);
	osd_draw_view(o, &v);
	return clock_us() - t0;
}

void osd_run_done(osd_run_t *r, uint64_t now_us)
{
	r->t_osd = now_us;
}
