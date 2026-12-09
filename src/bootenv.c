/*
 * bootenv: read or change one kernel argument in the U-Boot environment.
 *
 *   bootenv [-f FILE] [-b BACKUP] get-arg NAME          print NAME's value
 *   bootenv [-f FILE] [-b BACKUP] set-arg NAME VALUE    change or add it
 *
 * The argument lives in the env variable sys_bootargs ("... NAME=VALUE ...").
 * Used for rk_dma_heap_cma, the size of the video memory pool, which the
 * kernel only reads at boot.
 *
 * Env layout (U-Boot, single copy, as the Luckfox SDK writes it): 32768
 * bytes = little-endian CRC32 of the remaining 32764 bytes, then
 * "key=value\0" entries, an empty entry ("\0") at the end, zero padding.
 *
 * Default FILE is /dev/block/by-name/env, accepted only when it is a
 * partition of an SD card / eMMC (mmcblk). Writing is refused when the image
 * has a bad CRC, so a damaged or unknown env is never rewritten. The new
 * image is written in one go, flushed and read back; with -b the old image
 * is saved there first.
 *
 * Exit: 0 ok, 1 usage / not found, 2 refused (bad env), 3 I/O error.
 */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#ifdef __linux__
#include <linux/fs.h>
#endif

#define ENV_SIZE  32768
#define DATA_SIZE (ENV_SIZE - 4)
#define DEF_FILE  "/dev/block/by-name/env"
#define VAR       "sys_bootargs"

static uint32_t crc32(const uint8_t *p, size_t n)
{
	uint32_t c = 0xffffffffu;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xedb88320u & -(c & 1));
	}
	return ~c;
}

static uint32_t get_le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static int read_all(int fd, uint8_t *buf, size_t n)
{
	size_t got = 0;
	while (got < n) {
		ssize_t r = pread(fd, buf + got, n - got, got);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		got += r;
	}
	return 0;
}

static int write_all(int fd, const uint8_t *buf, size_t n)
{
	size_t done = 0;
	while (done < n) {
		ssize_t r = pwrite(fd, buf + done, n - done, done);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		done += r;
	}
	return 0;
}

/* image -> checked; returns 0 when the CRC matches and the data is a proper
 * list of entries */
static int env_check(const uint8_t *img)
{
	if (get_le32(img) != crc32(img + 4, DATA_SIZE))
		return -1;
	const uint8_t *d = img + 4;
	for (size_t i = 0; i < DATA_SIZE - 1; i++)
		if (d[i] == 0 && d[i + 1] == 0)
			return 0;
	return -1;
}

/* value of env variable `name` (points into img), or NULL */
static const char *env_get(const uint8_t *img, const char *name)
{
	const char *p = (const char *)img + 4, *end = p + DATA_SIZE;
	size_t nl = strlen(name);
	while (p < end && *p) {
		if (!strncmp(p, name, nl) && p[nl] == '=')
			return p + nl + 1;
		p += strlen(p) + 1;
	}
	return NULL;
}

/* "NAME=" token in an argument string: start of the value and its length */
static const char *arg_find(const char *args, const char *name, size_t *len)
{
	size_t nl = strlen(name);
	const char *p = args;
	while (*p) {
		while (*p == ' ')
			p++;
		const char *tok = p;
		while (*p && *p != ' ')
			p++;
		if ((size_t)(p - tok) > nl && !strncmp(tok, name, nl) && tok[nl] == '=') {
			*len = p - tok - nl - 1;
			return tok + nl + 1;
		}
	}
	return NULL;
}

/* rebuild the image with sys_bootargs = `args`, other entries kept in order */
static int env_rebuild(const uint8_t *old, const char *args, uint8_t *out)
{
	memset(out, 0, ENV_SIZE);
	char *w = (char *)out + 4, *wend = w + DATA_SIZE - 1;   /* keep the final \0 */
	const char *p = (const char *)old + 4, *end = p + DATA_SIZE;
	int found = 0;
	size_t al = strlen(args);
	while (p < end && *p) {
		size_t l = strlen(p);
		if (!strncmp(p, VAR "=", sizeof(VAR))) {
			found = 1;
			if (w + sizeof(VAR) + al + 1 > wend)
				return -1;
			memcpy(w, VAR "=", sizeof(VAR));        /* "sys_bootargs=" */
			memcpy(w + sizeof(VAR), args, al + 1);
			w += sizeof(VAR) + al + 1;
		} else {
			if (w + l + 1 > wend)
				return -1;
			memcpy(w, p, l + 1);
			w += l + 1;
		}
		p += l + 1;
	}
	if (!found)
		return -1;	/* main() only gets here when sys_bootargs exists */
	uint32_t c = crc32(out + 4, DATA_SIZE);
	out[0] = c; out[1] = c >> 8; out[2] = c >> 16; out[3] = c >> 24;
	return 0;
}

static int valid_token(const char *s, int value)
{
	if (!*s)
		return 0;
	for (; *s; s++)
		if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
		      *s == '_' || (value && (*s == '.' || *s == '@' || *s == ','))))
			return 0;
	return 1;
}

static int usage(void)
{
	fprintf(stderr, "usage: bootenv [-f FILE] [-b BACKUP] get-arg NAME\n"
			"       bootenv [-f FILE] [-b BACKUP] set-arg NAME VALUE\n");
	return 1;
}

int main(int argc, char **argv)
{
	const char *file = DEF_FILE, *backup = NULL;
	int o;
	while ((o = getopt(argc, argv, "f:b:")) != -1) {
		if (o == 'f') file = optarg;
		else if (o == 'b') backup = optarg;
		else return usage();
	}
	argc -= optind; argv += optind;
	int set = argc == 3 && !strcmp(argv[0], "set-arg");
	if (!set && !(argc == 2 && !strcmp(argv[0], "get-arg")))
		return usage();
	const char *name = argv[1], *value = set ? argv[2] : NULL;
	if (!valid_token(name, 0) || (set && !valid_token(value, 1))) {
		fprintf(stderr, "bootenv: bad name or value\n");
		return 1;
	}

	if (!strcmp(file, DEF_FILE)) {
		char real[PATH_MAX];
		if (!realpath(file, real) || !strstr(real, "mmcblk")) {
			fprintf(stderr, "bootenv: %s is not on an SD card / eMMC: not supported\n", file);
			return 2;
		}
	}
	int fd = open(file, set ? O_RDWR : O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "bootenv: %s: %s\n", file, strerror(errno));
		return 3;
	}
	static uint8_t img[ENV_SIZE], neu[ENV_SIZE], back[ENV_SIZE];
	if (read_all(fd, img, ENV_SIZE)) {
		fprintf(stderr, "bootenv: %s: cannot read %d bytes\n", file, ENV_SIZE);
		return 3;
	}
	if (env_check(img)) {
		fprintf(stderr, "bootenv: %s: CRC or layout wrong, not a U-Boot env I can change\n", file);
		return 2;
	}
	const char *args = env_get(img, VAR);
	if (!args) {
		fprintf(stderr, "bootenv: no %s in the env\n", VAR);
		return 2;
	}
	size_t vl;
	const char *cur = arg_find(args, name, &vl);

	if (!set) {
		if (!cur)
			return 1;
		printf("%.*s\n", (int)vl, cur);
		return 0;
	}

	if (cur && vl == strlen(value) && !strncmp(cur, value, vl)) {
		printf("unchanged\n");
		return 0;
	}
	char nargs[DATA_SIZE];
	if (cur) {
		size_t pre = cur - args;
		snprintf(nargs, sizeof nargs, "%.*s%s%s", (int)pre, args, value, cur + vl);
	} else {
		snprintf(nargs, sizeof nargs, "%s %s=%s", args, name, value);
	}
	if (env_rebuild(img, nargs, neu)) {
		fprintf(stderr, "bootenv: env full\n");
		return 2;
	}

	if (backup) {
		int b = open(backup, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (b < 0 || write_all(b, img, ENV_SIZE) || fsync(b) || close(b)) {
			fprintf(stderr, "bootenv: cannot save the backup %s, nothing changed\n", backup);
			return 3;
		}
	}
	if (write_all(fd, neu, ENV_SIZE) || fsync(fd)) {
		fprintf(stderr, "bootenv: %s: write failed: %s\n", file, strerror(errno));
		return 3;
	}
#ifdef BLKFLSBUF
	ioctl(fd, BLKFLSBUF, 0);   /* block device: read back from the card, not the cache */
#endif
	if (read_all(fd, back, ENV_SIZE) || memcmp(back, neu, ENV_SIZE)) {
		fprintf(stderr, "bootenv: %s: read-back differs after writing!%s\n", file,
			backup ? " The old env is in the backup file." : "");
		return 3;
	}
	close(fd);
	printf("changed\n");
	return 0;
}
