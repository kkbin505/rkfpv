/* txdrop.c: the arithmetic, and a real UDP socket that overflows */
#include "txdrop.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int n, bad;
#define CHECK(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static char dir[] = "/tmp/test_txdrop.XXXXXX";
static void put(const char *name, long v)
{
	char p[100];
	snprintf(p, sizeof(p), "%s/%s", dir, name);
	FILE *f = fopen(p, "w");
	fprintf(f, "%ld\n", v);
	fclose(f);
}

static const char *osd(txdrop_t *t)
{
	static char b[16];
	txdrop_osd(t, b, sizeof(b));
	return b;
}

int main(void)
{
	CHECK(txdrop_permille(1000, 0, 1500, 0) == 0);
	CHECK(txdrop_permille(1000, 100, 1350, 0) == 100);
	CHECK(txdrop_permille(1000, 0, 750, 750) == 500);
	CHECK(txdrop_permille(1000, 500, 375, 375) == 750);      /* both stages */
	CHECK(txdrop_permille(100000, 1, 150000, 0) == 1);       /* never shown as 0 */
	CHECK(txdrop_permille(0, 0, 0, 0) == 0 && txdrop_permille(10, 50, 0, 0) == 1000);

	txdrop_t t;
	txdrop_init(&t);
	CHECK(!strcmp(osd(&t), ""));
	CHECK(mkdtemp(dir) != NULL);
	t.stats_dir = dir;
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t l = sizeof(a);
	int r = socket(AF_INET, SOCK_DGRAM, 0), s = socket(AF_INET, SOCK_DGRAM, 0), small = 4096;
	setsockopt(r, SOL_SOCKET, SO_RCVBUF, &small, sizeof(small));
	CHECK(!bind(r, (struct sockaddr *)&a, sizeof(a)) && !getsockname(r, (struct sockaddr *)&a, &l));
	int port = ntohs(a.sin_port);
	uint64_t now = 5000, sent = 100;
	put("tx_packets", 1000); put("tx_dropped", 7);
	txdrop_poll(&t, port, sent, now);
	CHECK(!strcmp(osd(&t), ""));                             /* one look: no rate yet */
	put("tx_packets", 1150);
	txdrop_poll(&t, port, sent += 100, now += 500);
	CHECK(!strcmp(osd(&t), ""));                             /* not before a second */
	txdrop_poll(&t, port, sent, now += 500);
	CHECK(!strcmp(osd(&t), "DROP 0%"));
	/* the driver drops 2 of 100 */
	put("tx_packets", 1248); put("tx_dropped", 9);
	txdrop_poll(&t, port, sent += 66, now += 1000);
	CHECK(!strcmp(osd(&t), "DROP 2.0%"));
	/* nobody reads the socket: nearly all of 100 packets overflow */
	char b[1400] = "";
	int got = 0;
	for (int i = 0; i < 100; i++)
		sendto(s, b, sizeof(b), 0, (struct sockaddr *)&a, sizeof(a));
	while (recv(r, b, sizeof(b), MSG_DONTWAIT) > 0) got++;
	put("tx_packets", 1248 + got);
	txdrop_poll(&t, port, sent += 100, now += 1000);
	CHECK(got < 20 && t.permille == (100 - got) * 10);
	/* adapter swapped (counters from 0): no nonsense, then right again */
	put("tx_packets", 5); put("tx_dropped", 0);
	txdrop_poll(&t, port, sent += 100, now += 1000);
	put("tx_packets", 155);
	txdrop_poll(&t, port, sent += 100, now += 1000);
	CHECK(!strcmp(osd(&t), "DROP 0%"));
	/* wfb_tx gone: unknown, not 0 */
	close(r);
	txdrop_poll(&t, port, sent += 100, now += 1000);
	CHECK(!strcmp(osd(&t), ""));
	char p[100];
	snprintf(p, sizeof(p), "%s/tx_packets", dir); unlink(p);
	snprintf(p, sizeof(p), "%s/tx_dropped", dir); unlink(p);
	rmdir(dir);
	close(s);
	printf("txdrop: %d/%d ok\n", n - bad, n);
	return bad != 0;
}
