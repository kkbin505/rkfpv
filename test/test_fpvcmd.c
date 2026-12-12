/*
 * Unit test of src/fpvcmd.c: argument / command checks, and running a fake
 * fpv (shell script) for the timeout, output-size and signal rules.
 *
 *   build-host/test_fpvcmd <scratch dir>
 */
#include "../src/fpvcmd.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int passed, failed;

static void check(const char *name, int cond, const char *detail)
{
	if (cond) {
		passed++;
		printf("ok   %s\n", name);
	} else {
		failed++;
		printf("FAIL %s %s\n", name, detail ? detail : "");
	}
}

static char g_fpv[512];

static void write_fpv(const char *body)
{
	FILE *f = fopen(g_fpv, "w");
	if (!f) {
		perror(g_fpv);
		exit(2);
	}
	fprintf(f, "#!/bin/sh\n%s\n", body);
	fclose(f);
	chmod(g_fpv, 0755);
}

/* run with args given as one string, returns malloc'd output */
static char *run(const char *line, int timeout_ms, size_t *len)
{
	static char buf[16384];
	char *args[FPVCMD_MAX_ARGS + 8];
	int n = 0;
	snprintf(buf, sizeof buf, "%s", line);
	for (char *s = strtok(buf, " "); s && n < FPVCMD_MAX_ARGS + 8; s = strtok(NULL, " "))
		args[n++] = s;
	char *out = fpvcmd_run(g_fpv, args, n, timeout_ms, len);
	if (out) {
		char *z = realloc(out, *len + 1);
		if (z) {
			z[*len] = '\0';
			out = z;
		}
	}
	return out;
}

static int has(const char *out, const char *s) { return out && strstr(out, s) != NULL; }

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: test_fpvcmd <scratch dir>\n");
		return 2;
	}
	const char *dir = argv[1];
	snprintf(g_fpv, sizeof g_fpv, "%s/fpv", dir);
	signal(SIGPIPE, SIG_IGN);       /* like fpvd and dvrhttpd */

	/* ---- arguments */
	static const char *const good[] = {
		"bitrate", "4000", "-30", "1280x720", "true", "auto", "/userdata/iq",
		"/oem/usr/share/iqfiles", "rec_0001_00.mp4", "--yes",
		"crosshair:1:500:500,battery:1:20:930,rssi:0:980:40,flight_mode:1:500:960", NULL
	};
	for (int i = 0; good[i]; i++) {
		char name[160];
		snprintf(name, sizeof name, "valid arg: %.120s", good[i]);
		check(name, fpvcmd_valid_arg(good[i]), NULL);
	}
	static const char *const bad[] = {
		"", "a b", "$(reboot)", "`id`", "a;b", "a|b", "a&b", "a>b", "a<b", "'x'", "\"x\"",
		"a\\b", "../etc/x", "/userdata/../etc", "a\nb", "a\tb", "a\x01", "*", "~root", "a=b", "\xc3\xa9", NULL
	};
	for (int i = 0; bad[i]; i++) {
		char name[64];
		snprintf(name, sizeof name, "invalid arg #%d", i);
		check(name, !fpvcmd_valid_arg(bad[i]), bad[i]);
	}
	char longarg[FPVCMD_MAX_ARG_LEN + 2];
	memset(longarg, 'a', sizeof longarg);
	longarg[FPVCMD_MAX_ARG_LEN] = '\0';
	check("arg of FPVCMD_MAX_ARG_LEN ok", fpvcmd_valid_arg(longarg), NULL);
	longarg[FPVCMD_MAX_ARG_LEN] = 'a';
	longarg[FPVCMD_MAX_ARG_LEN + 1] = '\0';
	check("longer arg refused", !fpvcmd_valid_arg(longarg), NULL);

	/* ---- commands */
	struct { const char *line; int ok; } cmds[] = {
		{ "status", 1 }, { "version", 1 }, { "blackbox", 1 }, { "blackbox status", 1 },
		{ "blackbox selftest", 0 }, { "blackbox selftest -r 100", 0 }, { "dvr format --yes", 1 },
		{ "iq status", 1 }, { "sh", 0 }, { "reboot", 0 }, { "get --json", 0 },
		{ "dvr --json format", 0 },
	};
	for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
		char b[64], *a[8];
		int n = 0;
		snprintf(b, sizeof b, "%s", cmds[i].line);
		for (char *s = strtok(b, " "); s; s = strtok(NULL, " "))
			a[n++] = s;
		char name[96];
		snprintf(name, sizeof name, "%s: %s", cmds[i].ok ? "allowed" : "refused", cmds[i].line);
		check(name, (fpvcmd_check(a, n) == NULL) == cmds[i].ok, fpvcmd_check(a, n));
	}

	size_t len;
	char *out;

	/* ---- normal run, many arguments, long argument */
	write_fpv("printf '{\"ok\":true,\"n\":%d,\"last\":\"%s\"}\\n' $# \"$(eval echo \\${$#})\"");
	char line[16384];
	int p = snprintf(line, sizeof line, "set");
	for (int i = 0; i < 63; i++)
		p += snprintf(line + p, sizeof line - (size_t)p, " k%d %d", i, i);
	out = run(line, 5000, &len);
	check("set with 126 arguments runs", has(out, "\"n\":128") && has(out, "\"last\":\"--json\""), out);
	free(out);
	p = snprintf(line, sizeof line, "set");
	for (int i = 0; i < FPVCMD_MAX_ARGS; i++)
		p += snprintf(line + p, sizeof line - (size_t)p, " x");
	out = run(line, 5000, &len);
	check("more than FPVCMD_MAX_ARGS refused", has(out, "too many arguments"), out);
	free(out);
	out = run("set iq_dir /userdata/iq", 5000, &len);
	check("iq_dir path passes", has(out, "\"ok\":true"), out);
	free(out);

	/* ---- the child gets default signal handling (SIGPIPE not ignored) */
	write_fpv("ign=$(sed -n 's/^SigIgn:[[:space:]]*//p' /proc/self/status)\n"
		  "printf '{\"ok\":true,\"ign\":\"%s\"}\\n' \"$ign\"");
	out = run("status", 5000, &len);
	check("child: no ignored signals", has(out, "\"ign\":\"0000000000000000\""), out);
	free(out);

	/* ---- timeout kills the whole process group */
	char pidfile[600];
	snprintf(pidfile, sizeof pidfile, "%s/grandchild.pid", dir);
	unlink(pidfile);
	char body[1400];
	snprintf(body, sizeof body,
		 "sleep 30 > /dev/null 2>&1 &\necho $! > %s\nsleep 30", pidfile);
	write_fpv(body);
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	out = run("status", 500, &len);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	double secs = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
	check("timeout reported", has(out, "fpv timed out") && secs < 3, out);
	free(out);
	int gpid = 0;
	FILE *f = fopen(pidfile, "r");
	if (f) {
		if (fscanf(f, "%d", &gpid) != 1)
			gpid = 0;
		fclose(f);
	}
	/* killed processes are reaped by init (or us, no: they are not our
	 * children); give it a moment */
	int alive = 1;
	for (int i = 0; i < 50 && gpid > 0; i++) {
		char st[64], s[256] = "";
		snprintf(st, sizeof st, "/proc/%d/stat", gpid);
		FILE *g = fopen(st, "r");
		if (!g) {
			alive = 0;
			break;
		}
		if (!fgets(s, sizeof s, g))
			s[0] = '\0';
		fclose(g);
		char *rp = strrchr(s, ')');
		if (rp && rp[1] == ' ' && rp[2] == 'Z') {
			alive = 0;      /* zombie: dead, waiting for its reaper */
			break;
		}
		usleep(20000);
	}
	check("timeout also killed fpv's background child", gpid > 0 && !alive, NULL);
	if (gpid > 0 && alive)
		kill(gpid, SIGKILL);

	/* ---- output size */
	write_fpv("head -c 300000 /dev/zero | tr '\\000' a");
	out = run("log", 5000, &len);
	check("output > 256 KB: error object", has(out, "\"ok\":false") && has(out, "output too large"), out);
	free(out);
	write_fpv("head -c 262144 /dev/zero | tr '\\000' a");
	out = run("log", 5000, &len);
	check("output of exactly 256 KB passes", out && len == 262144, NULL);
	free(out);

	/* ---- hotspot rule */
	{
		char *fmt[] = { "dvr", "format", "--yes" }, *mf[] = { "mode", "fpv" },
		     *md[] = { "mode", "debug" }, *dl[] = { "dvr", "list" }, *m1[] = { "mode" };
		check("cable only: dvr format", fpvcmd_cable_only(fmt, 3), NULL);
		check("cable only: mode fpv", fpvcmd_cable_only(mf, 2), NULL);
		check("hotspot ok: mode debug", !fpvcmd_cable_only(md, 2), NULL);
		check("hotspot ok: dvr list", !fpvcmd_cable_only(dl, 2), NULL);
		check("hotspot ok: mode (status)", !fpvcmd_cable_only(m1, 1), NULL);
		check("cable iface: usb0", fpvcmd_cable_iface("usb0"), NULL);
		check("cable iface: rndis0", fpvcmd_cable_iface("rndis0"), NULL);
		check("cable iface: lo", fpvcmd_cable_iface("lo"), NULL);
		check("hotspot iface: wlan0", !fpvcmd_cable_iface("wlan0"), NULL);
		check("hotspot iface: eth0", !fpvcmd_cable_iface("eth0"), NULL);
		check("hotspot iface: lo0 is not lo", !fpvcmd_cable_iface("lo0"), NULL);
		check("hotspot iface: unknown (NULL)", !fpvcmd_cable_iface(NULL), NULL);
	}

	/* ---- fpv missing / silent */
	write_fpv("exit 0");
	out = run("status", 5000, &len);
	check("no output reported", has(out, "no output"), out);
	free(out);

	printf("%d/%d passed\n", passed, passed + failed);
	return failed ? 1 : 0;
}
