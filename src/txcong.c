#include "txcong.h"

int txcong_limit(const txcong_t *t, int target)
{
	return t->cap && t->cap < target ? t->cap : target;
}

int txcong_recent(const txcong_t *t, uint64_t now, uint64_t ms)
{
	return t->drop_ms && now - t->drop_ms <= ms;
}

void txcong_reset(txcong_t *t)
{
	t->cap = t->before = t->few = 0;
	t->cut_ms = t->raise_ms = t->hold_ms = 0;
}

static int floor_kbps(int target)
{
	return target < TXCONG_FLOOR_KBPS ? target : TXCONG_FLOOR_KBPS;
}

int txcong_step(txcong_t *t, long long counter, int target, uint64_t now)
{
	int old = t->cap;

	if (counter < 0) {              /* adapter gone: a new count next time */
		t->primed = 0;
		return 0;
	}
	long long d = t->primed && counter > t->last ? counter - t->last : 0;
	t->last = counter;
	t->primed = 1;

	if (t->cap >= target)           /* a slower profile is below it anyway */
		t->cap = 0;
	if (!t->hold_ms || (t->drop_ms && now - t->drop_ms > TXCONG_FORGET_MS))
		t->hold_ms = TXCONG_HOLD_MS;

	if (d > 0) {
		t->drops += (unsigned long)d;
		if (!txcong_recent(t, now, TXCONG_GAP_MS))
			t->few = 0;
		t->drop_ms = now;
		t->few += d < 1000 ? (int)d : 1000;
		if (t->few < TXCONG_MIN_DROPS || (t->cut_ms && now - t->cut_ms < TXCONG_SETTLE_MS))
			return t->cap != old;
		int cap = txcong_limit(t, target);
		if (t->raise_ms && now - t->raise_ms <= TXCONG_PROBE_MS) {
			cap = t->before * 95 / 100;
			t->hold_ms *= 2;
			if (t->hold_ms > TXCONG_HOLD_MAX_MS)
				t->hold_ms = TXCONG_HOLD_MAX_MS;
		} else {
			cap = cap * 80 / 100;
		}
		t->raise_ms = 0;
		t->few = 0;
		t->cap = cap > floor_kbps(target) ? cap : floor_kbps(target);
		t->cut_ms = now;
		t->cuts++;
		return t->cap != old;
	}

	if (t->cap && now - t->drop_ms >= t->hold_ms &&
	    now - (t->raise_ms ? t->raise_ms : t->cut_ms) >= TXCONG_STEP_MS) {
		t->before = t->cap;
		t->cap += target / 20 > 50 ? target / 20 : 50;
		if (t->cap >= target)
			t->cap = 0;
		t->raise_ms = now;
	}
	return t->cap != old;
}
