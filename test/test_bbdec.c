/*
 * bbdec test driver: decodes one log from a file and prints every frame.
 *
 *   test_bbdec FILE [seed]
 *
 * Bytes are fed in random chunk sizes (1..300, from seed; 0 = one call) so
 * frames split across calls are exercised. Output, one line per frame:
 *   I,v0,v1,...   P,...   S,...   G,...   H,...
 * then "END frames=N corrupt=N events=N ended=0|1 mah=X unsupported=why".
 * Only the first log in the file is decoded (bblog feeds one log at a time).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/bbdec.h"

static void on_frame(bbdec_t *d, char type, void *ctx)
{
	(void)ctx;
	const int32_t *v = type == 'S' ? d->slow : type == 'G' ? d->gps : type == 'H' ? d->home : d->cur;
	int n = d->def[type == 'S' ? 2 : type == 'G' ? 3 : type == 'H' ? 4 : 0].n;
	printf("%c", type);
	for (int i = 0; i < n; i++)
		printf(",%d", v[i]);
	printf("\n");
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s FILE [seed]\n", argv[0]);
		return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) {
		perror(argv[1]);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	unsigned char *b = malloc((size_t)len + 1);
	if (!b || fread(b, 1, (size_t)len, f) != (size_t)len)
		return 1;
	fclose(f);
	unsigned seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
	srand(seed);

	static bbdec_t d;
	bbd_init(&d, on_frame, NULL);
	long pos = 0;
	while (pos < len) {
		long k = seed ? 1 + rand() % 300 : len;
		if (k > len - pos)
			k = len - pos;
		bbd_feed(&d, b + pos, (size_t)k);
		pos += k;
	}
	float v, a;
	int r;
	uint32_t m;
	printf("END frames=%lu corrupt=%lu events=%lu ended=%d mah=%.1f", d.frames, d.corrupt, d.events,
	       d.ended, d.mah);
	if (bbd_volts(&d, &v))
		printf(" volts=%.2f", v);
	if (bbd_amps(&d, &a))
		printf(" amps=%.2f", a);
	if (bbd_rssi(&d, &r))
		printf(" rssi=%d", r);
	if (bbd_modes(&d, &m))
		printf(" modes=%u", m);
	printf(" unsupported=%s\n", d.unsupported ? d.why : "-");
	free(b);
	return 0;
}
