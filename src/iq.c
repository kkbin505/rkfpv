/* IQ file with fallback: see iq.h. Moved from rkfpv's main.c. */
#include "iq.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "isp.h"

static char g_dir[160], g_used[160], g_note[96];
static int g_fallback, g_custom;
/* this start counted in <dir>/.tries; the count before it, restored when the
 * start ends for a reason that is not the IQ file's (stopped before the
 * first frame, no sensor) */
static int g_counted, g_tries_prev;

static void tries_path(const char *dir, char *out, size_t n)
{
	snprintf(out, n, "%s/.tries", dir);
}

static int tries_read(const char *dir)
{
	char p[200];
	int n = 0;
	tries_path(dir, p, sizeof p);
	FILE *f = fopen(p, "r");
	if (f) {
		if (fscanf(f, "%d", &n) != 1)
			n = 0;
		fclose(f);
	}
	return n;
}

static void tries_write(const char *dir, int n)
{
	char p[200];
	tries_path(dir, p, sizeof p);
	if (n <= 0) {
		unlink(p);
		return;
	}
	FILE *f = fopen(p, "w");
	if (f) {
		fprintf(f, "%d\n", n);
		fflush(f);
		fsync(fileno(f));
		fclose(f);
	}
}

static void write_status(void)
{
	FILE *f = fopen(ISP_STATUS ".tmp", "w");
	if (!f)
		return;
	fprintf(f, "sensor=%s\niq_dir=%s\nconfigured=%s\nfallback=%d\nnote=%s\n",
		isp_sensor_name(), g_used, g_dir, g_fallback, g_note);
	fclose(f);
	rename(ISP_STATUS ".tmp", ISP_STATUS);
}

static int start(const char *dir, const char *stock, int fps, int mirror, int flip, int sw, int sh)
{
	g_custom = strcmp(dir, stock) != 0;
	snprintf(g_dir, sizeof g_dir, "%s", dir);
	snprintf(g_used, sizeof g_used, "%s", dir);
	if (g_custom) {
		int tries = tries_read(dir);
		if (tries >= 2) {
			fprintf(stderr, "iq: custom IQ in %s failed %d starts in a row, using stock\n",
				dir, tries);
			snprintf(g_note, sizeof g_note, "custom IQ failed %d starts in a row", tries);
			g_fallback = 1;
			snprintf(g_used, sizeof g_used, "%s", stock);
		} else {
			tries_write(dir, tries + 1);
			g_counted = 1;
			g_tries_prev = tries;
		}
	}
	int r = isp_start(g_used, fps, mirror, flip, sw, sh);
	if (r == 0)
		return 0;
	if (r == ISP_ERR_SENSOR) {      /* no camera: not the IQ file */
		if (g_counted)
			tries_write(dir, g_tries_prev);
		g_counted = 0;
		return r;
	}
	if (!g_custom || g_fallback)
		return r;
	fprintf(stderr, "iq: custom failed, using stock\n");
	snprintf(g_note, sizeof g_note, "rkaiq could not start with the custom IQ");
	g_fallback = 1;
	snprintf(g_used, sizeof g_used, "%s", stock);
	return isp_start(g_used, fps, mirror, flip, sw, sh);
}

int iq_start(const char *dir, const char *stock, int fps, int mirror, int flip,
	     int sensor_w, int sensor_h)
{
	int r = start(dir, stock, fps, mirror, flip, sensor_w, sensor_h);
	write_status();
	return r;
}

void iq_first_frame(void)
{
	if (g_custom && !g_fallback)
		tries_write(g_dir, 0);
	g_counted = 0;
}

void iq_stopped_early(void)
{
	if (g_counted) {
		tries_write(g_dir, g_tries_prev);
		g_counted = 0;
	}
}
