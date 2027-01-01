/*
 * Adaptive link, air side, speaking OpenIPC adaptive-link's ground protocol
 * so PixelPilot and OpenIPC ground stations (alink_gs) drive it unchanged.
 *
 * Ground -> air: UDP to 10.5.0.10:9999 through the wfb tunnel (radio port
 * 160). We do not run wfb_tun: `wfb_rx -p 160` hands us the tunnel batches
 * and alink_tun_next() pulls the UDP payloads for port 9999 out of them.
 *
 * Payload: 4-byte big-endian length, then text
 *   ts:score:score:fec_rec:lost:rssi:snr:ants:penalty:fec_change[:idr_code]
 * score is 1000 (bad) .. 2000 (good).
 *
 * What we steer by (alink_signal): each ground station computes its score
 * its own way (PixelPilot's is RSSI only), so by default (ALINK_SIG_SNR)
 * the controller ignores it and uses the raw fields every sender fills:
 *   snr      best-antenna SNR, dB -> picks the row, as 1000 + 30 * snr
 *            (alink_snr_score); 0 or missing = unknown, the score is used
 *   lost     packets FEC could not repair -> one row down when it is a real
 *            share of the video: ALINK_LOSS_NOW_PCT in one report, about
 *            ALINK_LOSS_PCT over ALINK_LOSS_WIN_MS, or some in every report
 *            for ALINK_LOSS_RUN_MS. A short hole now and then is no reason:
 *            the uplink and interference cause those at every MCS.
 *            Once below the SNR's row only a large loss goes further down:
 *            a slower MCS keeps the channel busy longer and so catches more
 *            interference (Mini, SNR 18: MCS 1 lost more than MCS 3).
 *            The row left that way is barred for a while, longer each time
 *            it fails again (idea: Open8030's error rule)
 *   fec_rec  packets FEC repaired -> a longer wait before a step up
 * Senders report counts over their own window (PixelPilot: the last second,
 * every 100 ms), so one loss shows in several reports in a row: after a
 * step, losses are not counted for ALINK_LOSS_HOLD_MS. alink_gs 26.8 counts
 * each 100 ms on its own instead: a count that is back at 0 within
 * ALINK_PULSE_MS gives that away, and then the last second is summed up here.
 * ALINK_SIG_SCORE follows the sender's score as before.
 *
 * The profile table uses alink_drone's txprofiles.conf format, so tables
 * from the OpenIPC community load as they are.
 *
 * No I/O here: the caller feeds messages and the clock, and applies the
 * profile the controller picks. That keeps it testable on the PC.
 */
#ifndef RKFPV_ALINK_H
#define RKFPV_ALINK_H

#include <stddef.h>
#include <stdint.h>

#define ALINK_RECENT 32           /* reports kept: a second of them */
#define ALINK_MAX_PROFILES 20
#define ALINK_PORT 9999          /* UDP port the ground stations send to */

typedef struct {
	int lo, hi;              /* score range, inclusive */
	int short_gi;
	int mcs;
	int fec_k, fec_n;
	int bitrate;             /* kbit/s */
	int gop, power;          /* read, not applied yet */
	char roi[16];
	int bw;                  /* MHz, only used for the capacity check */
	int qp_delta;
} alink_profile_t;

typedef enum { ALINK_MSG_SCORE, ALINK_MSG_PAUSE, ALINK_MSG_RESUME, ALINK_MSG_OTHER } alink_msg_type_t;

typedef struct {
	alink_msg_type_t type;
	long ts;
	int score;
	int fec_rec, lost;
	int rssi;
	int snr;
	int ants, penalty, fec_change;
	char idr[8];             /* keyframe request code, "" = none */
} alink_msg_t;

/* Walks one wfb_tun batch ([u16 BE length][IPv4 packet]...). From *off,
 * finds the next IPv4/UDP packet to dport and points *pl at its payload.
 * Returns 1 found, 0 end of batch, -1 malformed batch (stop). */
int alink_tun_next(const uint8_t *b, size_t len, size_t *off, uint16_t dport,
		   const uint8_t **pl, size_t *pll);

/* 1 if the datagram is a whole length-prefixed alink message (sent straight
 * to us, not in a tunnel batch: a batch never starts with its own length) */
int alink_framed(const uint8_t *p, size_t len);

/* Parses one ground message (with or without the length prefix).
 * Returns 0 ok, -1 not an alink message. */
int alink_parse(const uint8_t *p, size_t len, alink_msg_t *m);

/* Loads txprofiles.conf. Returns the number of profiles, -1 on error
 * (message in err). Profiles are sorted by range; the table must cover
 * 999 (fallback) to 2000 without gaps. Bitrates above what the MCS and FEC
 * carry are clamped, with a note in warn. */
int alink_load_profiles(const char *path, alink_profile_t *p, int max,
			char *err, size_t errlen, char *warn, size_t warnlen);
int alink_parse_profiles(const char *text, alink_profile_t *p, int max,
			 char *err, size_t errlen, char *warn, size_t warnlen);

/* usable video kbit/s for an MCS / GI / width / FEC (half the PHY rate) */
int alink_capacity_kbps(int mcs, int short_gi, int bw, int fec_k, int fec_n);

enum { ALINK_SIG_SNR, ALINK_SIG_SCORE };

#define ALINK_SNR_SCALE 30        /* score = 1000 + 30 * SNR dB (SNR 0..33) */
int alink_snr_score(int snr_db);

typedef struct {
	alink_profile_t prof[ALINK_MAX_PROFILES];
	int nprof;
	int fallback_ms;         /* no message for this long -> one row down,
	                          * twice as long -> profile for 999 */
	int keyframe;            /* honour keyframe requests */
	int signal;              /* ALINK_SIG_*, set after init / reconfigure */

	/* state */
	int cur;                 /* applied profile, -1 = none yet (static config) */
	int have_msg, paused;
	int quiet_from;          /* row before the reports stopped, 0 = none */
	double smoothed;
	int last_score;          /* what picked the row (from SNR or the sender) */
	int last_snr, last_lost, last_fec;
	int max_kbps;            /* the caller's bitrate limit, 0 = the row's */
	uint64_t noisy_ms;       /* last report with losses or many repairs */
	/* a sender that counts each interval on its own (alink_gs): what it
	 * reported in the last second. short_counts >= 2 = it is one */
	struct { uint64_t ms; int lost, fec; } recent[ALINK_RECENT];
	int nrecent, short_counts, last_busy;
	uint64_t count_since_ms; /* counts above 0 since then, 0 = not */
	double loss_sum;         /* packets lost lately, fading over LOSS_WIN_MS */
	uint64_t loss_run_ms;    /* every report since then had losses, 0 = no */
	uint64_t loss_step_ms;   /* last step down for losses, 0 = none */
	uint64_t bar_until_ms[ALINK_MAX_PROFILES];   /* row failed: not before this */
	uint32_t bar_ms[ALINK_MAX_PROFILES];         /* how long that was */
	unsigned long loss_steps;
	uint64_t last_msg_ms, last_change_ms, up_since_ms;
	char last_idr[8];
	uint64_t last_idr_ms;
	unsigned long msgs;
} alink_t;

#define ALINK_PULSE_MS 500        /* a count over the last second lasts longer */
#define ALINK_MIN_CHANGE_MS 200   /* between two profile changes */
#define ALINK_HOLD_UP_MS 3000     /* a better score must last this long */
#define ALINK_HOLD_NOISY_MS 10000 /* the same while losses or many repairs go on */
#define ALINK_HOLD_FALLBACK_MS 1000
#define ALINK_IDR_MIN_MS 1000
#define ALINK_SMOOTH_UP 0.1
#define ALINK_SMOOTH_DOWN 1.0
#define ALINK_UP_MARGIN_DB 3      /* SNR mode: up only this far into the next row */
#define ALINK_LOSS_HOLD_MS 1500   /* losses this soon after a step: the old row's */
#define ALINK_LOSS_WIN_MS 3000
#define ALINK_LOSS_PCT 2          /* of the video packets, over LOSS_WIN_MS */
#define ALINK_LOSS_NOW_PCT 20     /* in one report: step at once */
#define ALINK_LOSS_RUN_MS 1500    /* longer than PixelPilot shows one loss */
#define ALINK_PKT_BITS 9000       /* a video packet, about */
#define ALINK_BAR_MS 10000        /* a row that lost packets is barred this long */
#define ALINK_BAR_MAX_MS 80000    /* doubled per failure up to this */
#define ALINK_BAR_AGAIN_MS 60000  /* failed this soon after the bar: double it */
#define ALINK_FEC_HOLD 20         /* fec_rec above this (per report): no step up */

typedef struct {
	int change;              /* 1: apply prof[to] (from = previous, -1 none) */
	int from, to;
	int keyframe;            /* 1: request an IDR now */
	const char *why;         /* "snr", "score", "lost", "fallback", "start" */
} alink_action_t;

void alink_init(alink_t *a, const alink_profile_t *p, int n, int fallback_ms, int keyframe);
/* swaps in a new table / settings (SIGHUP), keeps the link state */
void alink_reconfigure(alink_t *a, const alink_profile_t *p, int n, int fallback_ms, int keyframe);
void alink_on_msg(alink_t *a, const alink_msg_t *m, uint64_t now_ms, alink_action_t *act);
void alink_tick(alink_t *a, uint64_t now_ms, alink_action_t *act);
int alink_find(const alink_t *a, int score);

#endif
