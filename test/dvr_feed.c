/*
 * dvr_feed: run an H.265 Annex-B file through dvr.c and a DVR writer, as the
 * video program would (one frame = one access unit, split at the AUD NALs
 * x265 writes with aud=1), to check the writer's files with ffprobe.
 *
 *   dvr_feed <in.h265> <dir> <mp4|ts> <fps> <segment_s>
 */
#include "../src/dvr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern const dvr_writer dvr_lavf;

int main(int argc, char **argv)
{
	if (argc != 6) {
		fprintf(stderr, "usage: dvr_feed in.h265 dir mp4|ts fps segment_s\n");
		return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *b = malloc(n);
	if (!b || fread(b, 1, n, f) != (size_t)n) return 1;
	fclose(f);
	int ts = !strcmp(argv[3], "ts"), fps = atoi(argv[4]);
	dvr_config c = { .segment_s = atoi(argv[5]), .min_free_mb = 10, .overwrite = 1, .ts = ts,
			 .ring_bytes = 1 << 20,
			 .stream = { 1280, 720, fps, 3000, ts } };
	snprintf(c.dir, sizeof c.dir, "%s", argv[2]);
	dvr_t *d = dvr_create(&c, &dvr_lavf, 1);
	if (!d) return 1;
	dvr_start(d);
	/* access units: from one AUD (type 35) to the next */
	long start = -1, frames = 0;
	for (long i = 0; i + 4 <= n; i++) {
		if (!(b[i] == 0 && b[i + 1] == 0 && b[i + 2] == 1 && ((b[i + 3] >> 1) & 0x3f) == 35))
			continue;
		long s = i > 0 && b[i - 1] == 0 ? i - 1 : i;
		if (start >= 0) {
			dvr_push(d, b + start, s - start, (uint64_t)frames * 1000000 / fps + 5000000, 1);
			frames++;
			usleep(1000000 / fps / 4);      /* 4x real time */
		}
		start = s;
	}
	if (start >= 0) {
		dvr_push(d, b + start, n - start, (uint64_t)frames * 1000000 / fps + 5000000, 1);
		frames++;
	}
	char st[300];
	dvr_status(d, st, sizeof st);
	dvr_destroy(d);
	printf("%ld frames; %s\n", frames, st);
	return 0;
}
