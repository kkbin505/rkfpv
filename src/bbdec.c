/*
 * Streaming Betaflight blackbox decoder, see bbdec.h.
 *
 * Written from the blackbox log format as Betaflight writes it
 * (blackbox.c / blackbox_encoding.c) and as blackbox_decode reads it:
 * field values are int32, predictions use 32-bit wrap-around arithmetic.
 */
#include "bbdec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { D_I, D_P, D_S, D_G, D_H };

enum {                          /* encodings */
	E_SVB = 0, E_UVB = 1, E_NEG14 = 3, E_TAG8_8SVB = 6, E_TAG2_3S32 = 7,
	E_TAG8_4S16 = 8, E_NULL = 9, E_TAG2_3SVAR = 10,
};

enum {                          /* predictors */
	P_ZERO = 0, P_PREV = 1, P_LINE = 2, P_AVG2 = 3, P_MINTHR = 4, P_MOTOR0 = 5,
	P_INC = 6, P_HOME = 7, P_1500 = 8, P_VBATREF = 9, P_LASTTIME = 10, P_MINMOTOR = 11,
};

#define NEED    (-2)            /* frame continues past the bytes we have */
#define CORRUPT (-1)

#define EV_SYNC_BEEP 0
#define EV_INFLIGHT_ADJ 13
#define EV_RESUME 14
#define EV_DISARM 15
#define EV_FLIGHT_MODE 30
#define EV_LOG_END 255

/* ---- byte reader ------------------------------------------------------ */

typedef struct {
	const uint8_t *b;
	size_t p, n;
	int eof, bad;
} rd_t;

static uint32_t rb(rd_t *r)
{
	if (r->p >= r->n) {
		r->eof = 1;
		return 0;
	}
	return r->b[r->p++];
}

static uint32_t ruvb(rd_t *r)
{
	uint32_t v = 0;
	for (int s = 0; s < 35; s += 7) {
		uint32_t c = rb(r);
		if (r->eof)
			return 0;
		v |= (c & 0x7f) << s;
		if (!(c & 0x80))
			return v;
	}
	r->bad = 1;             /* more than 5 bytes: not a VB */
	return 0;
}

static int32_t zigzag(uint32_t v) { return (int32_t)((v >> 1) ^ (uint32_t)-(int32_t)(v & 1)); }
static int32_t rsvb(rd_t *r) { return zigzag(ruvb(r)); }

static int32_t sx(uint32_t v, int bits)
{
	uint32_t m = 1u << (bits - 1);
	v &= (bits == 32) ? 0xffffffffu : ((1u << bits) - 1);
	return (int32_t)((v ^ m) - m);
}

static void tag8_8svb(rd_t *r, int32_t *v, int count)
{
	if (count == 1) {
		v[0] = rsvb(r);
		return;
	}
	uint32_t h = rb(r);
	for (int i = 0; i < count; i++, h >>= 1)
		v[i] = (h & 1) ? rsvb(r) : 0;
}

/* selector 3 of TAG2_3S32 / TAG2_3SVARIABLE: 1..4 bytes per value, LE */
static void bytes3(rd_t *r, uint32_t lead, int32_t *v)
{
	for (int i = 0; i < 3; i++, lead >>= 2) {
		int nb = (int)(lead & 3) + 1;
		uint32_t x = 0;
		for (int k = 0; k < nb; k++)
			x |= rb(r) << (8 * k);
		v[i] = sx(x, nb * 8);
	}
}

static void tag2_3s32(rd_t *r, int32_t *v)
{
	uint32_t lead = rb(r), b;
	switch (lead >> 6) {
	case 0:
		v[0] = sx(lead >> 4, 2);
		v[1] = sx(lead >> 2, 2);
		v[2] = sx(lead, 2);
		break;
	case 1:
		v[0] = sx(lead, 4);
		b = rb(r);
		v[1] = sx(b >> 4, 4);
		v[2] = sx(b, 4);
		break;
	case 2:
		v[0] = sx(lead, 6);
		v[1] = sx(rb(r), 6);
		v[2] = sx(rb(r), 6);
		break;
	default:
		bytes3(r, lead, v);
	}
}

static void tag2_3svar(rd_t *r, int32_t *v)
{
	uint32_t lead = rb(r), b, c;
	switch (lead >> 6) {
	case 0:
		v[0] = sx(lead >> 4, 2);
		v[1] = sx(lead >> 2, 2);
		v[2] = sx(lead, 2);
		break;
	case 1:                 /* 5, 5, 4 bits */
		b = rb(r);
		v[0] = sx((lead & 0x3e) >> 1, 5);
		v[1] = sx(((lead & 0x01) << 4) | (b >> 4), 5);
		v[2] = sx(b, 4);
		break;
	case 2:                 /* 8, 7, 7 bits */
		b = rb(r);
		c = rb(r);
		v[0] = sx(((lead & 0x3f) << 2) | (b >> 6), 8);
		v[1] = sx(((b & 0x3f) << 1) | (c >> 7), 7);
		v[2] = sx(c, 7);
		break;
	default:
		bytes3(r, lead, v);
	}
}

/* data version 2: 0, 4, 8 or 16 bits each, nibble-packed, 16 bit big endian */
static void tag8_4s16(rd_t *r, int32_t *v)
{
	uint32_t sel = rb(r), buf = 0, c1, c2;
	int nib = 0;
	for (int i = 0; i < 4; i++, sel >>= 2) {
		switch (sel & 3) {
		case 0:
			v[i] = 0;
			break;
		case 1:
			if (!nib) {
				buf = rb(r);
				v[i] = sx(buf >> 4, 4);
				nib = 1;
			} else {
				v[i] = sx(buf, 4);
				nib = 0;
			}
			break;
		case 2:
			if (!nib)
				v[i] = sx(rb(r), 8);
			else {
				c1 = (buf << 4) & 0xff;
				buf = rb(r);
				v[i] = sx(c1 | (buf >> 4), 8);
			}
			break;
		case 3:
			if (!nib) {
				c1 = rb(r);
				c2 = rb(r);
				v[i] = sx((c1 << 8) | c2, 16);
			} else {
				c1 = (buf << 4) & 0xff;
				buf = rb(r);
				c1 |= buf >> 4;
				c2 = (buf << 4) & 0xff;
				buf = rb(r);
				c2 |= buf >> 4;
				v[i] = sx((c1 << 8) | c2, 16);
			}
			break;
		}
	}
}

/* raw (unpredicted) values of one frame */
static void read_fields(rd_t *r, const bbd_def_t *def, int32_t *raw)
{
	int32_t g[8];
	for (int i = 0; i < def->n && !r->eof && !r->bad;) {
		int k, cnt;
		switch (def->enc[i]) {
		case E_SVB:
			raw[i++] = rsvb(r);
			break;
		case E_UVB:
			raw[i++] = (int32_t)ruvb(r);
			break;
		case E_NEG14:
			raw[i++] = (int32_t)(0u - (uint32_t)sx(ruvb(r), 14));
			break;
		case E_NULL:
			raw[i++] = 0;
			break;
		case E_TAG8_8SVB:
			for (cnt = 1; cnt < 8 && i + cnt < def->n && def->enc[i + cnt] == E_TAG8_8SVB; cnt++)
				;
			tag8_8svb(r, g, cnt);
			for (k = 0; k < cnt; k++)
				raw[i + k] = g[k];
			i += cnt;
			break;
		case E_TAG2_3S32:
		case E_TAG2_3SVAR:
			if (def->enc[i] == E_TAG2_3S32)
				tag2_3s32(r, g);
			else
				tag2_3svar(r, g);
			for (k = 0; k < 3 && i + k < def->n; k++)
				raw[i + k] = g[k];
			i += 3;
			break;
		case E_TAG8_4S16:
			tag8_4s16(r, g);
			for (k = 0; k < 4 && i + k < def->n; k++)
				raw[i + k] = g[k];
			i += 4;
			break;
		default:
			r->bad = 1;
		}
	}
}

/* ---- header ------------------------------------------------------------ */

static int def_index(char c)
{
	switch (c) {
	case 'I': return D_I;
	case 'P': return D_P;
	case 'S': return D_S;
	case 'G': return D_G;
	case 'H': return D_H;
	}
	return -1;
}

/* "a,b,c" -> ints; returns the count */
static int parse_ints(const char *s, uint8_t *out)
{
	int n = 0;
	while (*s && n < BBD_MAXF) {
		out[n++] = (uint8_t)atoi(s);
		s = strchr(s, ',');
		if (!s)
			break;
		s++;
	}
	return n;
}

static void header_line(bbdec_t *d, char *line)
{
	char *v = strchr(line, ':');
	if (!v)
		return;
	*v++ = '\0';
	const char *k = line + 2;               /* after "H " */
	if (!strncmp(k, "Field ", 6) && k[6] && k[7] == ' ') {
		int t = def_index(k[6]);
		if (t < 0)
			return;
		bbd_def_t *def = &d->def[t];
		const char *what = k + 8;
		int n = 0;
		if (!strcmp(what, "name")) {
			char *s = v;
			while (*s && n < BBD_MAXF) {
				char *e = strchr(s, ',');
				size_t l = e ? (size_t)(e - s) : strlen(s);
				snprintf(def->name[n++], BBD_NAME, "%.*s", (int)l, s);
				if (!e)
					break;
				s = e + 1;
			}
			def->n = n;
		} else if (!strcmp(what, "signed")) {
			parse_ints(v, def->sign);
		} else if (!strcmp(what, "predictor")) {
			n = parse_ints(v, def->pred);
			if (t == D_P)
				def->n = n;     /* P frames have no names: I's */
		} else if (!strcmp(what, "encoding")) {
			parse_ints(v, def->enc);
		}
	} else if (!strcmp(k, "Data version")) {
		d->data_version = atoi(v);
	} else if (!strcmp(k, "I interval")) {
		d->i_interval = atoi(v);
	} else if (!strcmp(k, "P interval")) {
		const char *sl = strchr(v, '/');
		int a = atoi(v);
		if (sl) {                       /* old style: 1/4 = one P frame per 4 loops */
			int b = atoi(sl + 1);
			d->p_step = a > 0 ? b / a : 1;
		} else
			d->p_step = a;          /* loops per P frame */
	} else if (!strcmp(k, "minthrottle")) {
		d->minthrottle = atoi(v);
	} else if (!strcmp(k, "vbatref")) {
		d->vbatref = atoi(v);
	} else if (!strcmp(k, "acc_1G")) {
		d->acc_1g = atoi(v);
	} else if (!strcmp(k, "motorOutput")) {
		d->motor_min = atoi(v);
	} else if (!strcmp(k, "Firmware revision")) {
		const char *b = strstr(v, "Betaflight ");
		if (b)
			d->bf_major = atoi(b + 11);
	}
}

static int find_field(const bbd_def_t *def, const char *name)
{
	for (int i = 0; i < def->n; i++)
		if (!strcmp(def->name[i], name))
			return i;
	return -1;
}

static void unsupported(bbdec_t *d, const char *why)
{
	if (!d->unsupported)
		snprintf(d->why, sizeof d->why, "%s", why);
	d->unsupported = 1;
}

static void header_done(bbdec_t *d)
{
	d->in_header = 0;
	bbd_def_t *I = &d->def[D_I], *P = &d->def[D_P];
	if (!I->n) {
		unsupported(d, "no I frame fields");
		return;
	}
	if (d->data_version != 2)
		unsupported(d, "data version is not 2");
	if (P->n != I->n)
		unsupported(d, "P and I field counts differ");
	for (int i = 0; i < P->n; i++) {
		memcpy(P->name[i], I->name[i], BBD_NAME);
		P->sign[i] = I->sign[i];
	}
	if (d->p_step < 1)
		d->p_step = 1;
	for (int t = 0; t < 5; t++)
		for (int i = 0; i < d->def[t].n; i++) {
			int e = d->def[t].enc[i], p = d->def[t].pred[i];
			if (e != E_SVB && e != E_UVB && e != E_NEG14 && e != E_TAG8_8SVB && e != E_TAG2_3S32 &&
			    e != E_TAG8_4S16 && e != E_NULL && e != E_TAG2_3SVAR)
				unsupported(d, "unknown field encoding");
			if (p > P_MINMOTOR)
				unsupported(d, "unknown field predictor");
		}
	d->f_iter = find_field(I, "loopIteration");
	d->f_time = find_field(I, "time");
	d->f_vbat = find_field(I, "vbatLatest");
	d->f_amps = find_field(I, "amperageLatest");
	d->f_rssi = find_field(I, "rssi");
	d->f_motor0 = find_field(I, "motor[0]");
	d->f_mode = find_field(&d->def[D_S], "flightModeFlags");
	d->f_gps_lat = find_field(&d->def[D_G], "GPS_coord[0]");
	d->f_gps_lon = find_field(&d->def[D_G], "GPS_coord[1]");
	for (int i = 0; i < 3; i++) {
		char n[24];
		snprintf(n, sizeof n, "accSmooth[%d]", i);
		d->f_acc[i] = find_field(I, n);
	}
}

/* ---- frames ------------------------------------------------------------ */

static int frame_start(const bbdec_t *d, uint8_t c)
{
	return c == 'I' || c == 'P' || c == 'E' || (c == 'S' && d->def[D_S].n) ||
	       (c == 'G' && d->def[D_G].n) || (c == 'H' && d->def[D_H].n);
}

/* raw -> value for field i of frame type t (32-bit wrap-around) */
static int32_t predict(bbdec_t *d, int t, int i, int32_t raw, const int32_t *cur)
{
	const bbd_def_t *def = &d->def[t];
	uint32_t v = (uint32_t)raw;
	/* history: P frames the main frames before; G frames the last G frame */
	const int32_t *pv = t == D_P ? d->prev : t == D_G && d->have_gps ? d->gps : NULL;
	const int32_t *pv2 = t == D_P ? d->prev2 : pv;
	switch (def->pred[i]) {
	case P_ZERO:
		break;
	case P_PREV:
		if (pv)
			v += (uint32_t)pv[i];
		break;
	case P_LINE:
		if (pv)
			v += 2u * (uint32_t)pv[i] - (uint32_t)pv2[i];
		break;
	case P_AVG2:
		if (pv) {
			if (def->sign[i])
				v += (uint32_t)((int32_t)((uint32_t)pv[i] + (uint32_t)pv2[i]) / 2);
			else
				v += ((uint32_t)pv[i] + (uint32_t)pv2[i]) / 2;
		}
		break;
	case P_MINTHR:
		v += (uint32_t)d->minthrottle;
		break;
	case P_MOTOR0:
		if (d->f_motor0 >= 0 && d->f_motor0 < i)
			v += (uint32_t)cur[d->f_motor0];
		else
			unsupported(d, "motor[0] predictor without motor[0]");
		break;
	case P_INC:
		v += (uint32_t)d->p_step;
		if (pv)
			v += (uint32_t)pv[i];
		break;
	case P_HOME: {
		/* GPS_coord[0] from GPS_home[0], [1] from [1] */
		size_t l = strlen(def->name[i]);
		int k = l >= 3 && def->name[i][l - 2] == '1' ? 1 : 0;
		if (d->have_home && k < d->def[D_H].n)
			v += (uint32_t)d->home[k];
		break;
	}
	case P_1500:
		v += 1500;
		break;
	case P_VBATREF:
		v += (uint32_t)d->vbatref;
		break;
	case P_LASTTIME:
		v += (uint32_t)d->last_main_time;
		break;
	case P_MINMOTOR:
		v += (uint32_t)d->motor_min;
		break;
	}
	return (int32_t)v;
}

/* reads the frame's fields; NEED, CORRUPT or bytes used; out[] predicted */
static int read_frame(bbdec_t *d, int t, rd_t *r, int32_t *out)
{
	int32_t raw[BBD_MAXF];
	const bbd_def_t *def = &d->def[t];
	memset(raw, 0, sizeof raw);
	read_fields(r, def, raw);
	if (r->eof)
		return NEED;
	if (r->bad)
		return CORRUPT;
	for (int i = 0; i < def->n; i++)
		out[i] = predict(d, t, i, raw[i], out);
	return 0;
}

static int read_event(bbdec_t *d, rd_t *r)
{
	uint32_t type = rb(r), f;
	if (r->eof)
		return NEED;
	switch (type) {
	case EV_SYNC_BEEP:
	case EV_DISARM:
		ruvb(r);
		break;
	case EV_INFLIGHT_ADJ:
		f = rb(r);
		if (f & 0x80) {
			for (int i = 0; i < 4; i++)
				rb(r);
		} else
			rsvb(r);
		break;
	case EV_RESUME:
		ruvb(r);
		ruvb(r);
		if (!r->eof)
			d->have_main = 0;       /* deltas start again at the next I frame */
		break;
	case EV_FLIGHT_MODE:
		ruvb(r);
		ruvb(r);
		break;
	case EV_LOG_END: {
		static const char end[] = "End of log";
		for (size_t i = 0; i < sizeof end - 1; i++)
			if (rb(r) != (uint8_t)end[i] && !r->eof)
				return CORRUPT;
		if (r->eof)
			return NEED;
		d->ended = 1;
		return 0;                       /* nothing follows: no next-byte check */
	}
	default:
		return CORRUPT;
	}
	if (r->eof)
		return NEED;
	return r->bad ? CORRUPT : 0;
}

static void main_frame_done(bbdec_t *d, char type)
{
	if (d->f_time >= 0) {
		int32_t t = d->cur[d->f_time];
		if (d->f_amps >= 0 && d->have_mah_time) {
			int32_t dt = (int32_t)((uint32_t)t - (uint32_t)d->mah_time);
			if (dt > 0 && dt < 1000000 && d->cur[d->f_amps] > 0)
				d->mah += (double)d->cur[d->f_amps] * dt / 3.6e8;   /* 0.01 A x us -> mAh */
		}
		d->mah_time = t;
		d->have_mah_time = 1;
		d->last_main_time = t;
	}
	if (d->f_acc[0] >= 0 && d->f_acc[1] >= 0 && d->f_acc[2] >= 0) {
		int64_t sq = 0;
		for (int i = 0; i < 3; i++)
			sq += (int64_t)d->cur[d->f_acc[i]] * d->cur[d->f_acc[i]];
		if (sq > d->acc_peak_sq) {
			d->acc_peak_sq = sq;
			for (int i = 0; i < 3; i++)
				d->acc_peak[i] = d->cur[d->f_acc[i]];
		}
	}
	memcpy(d->prev2, type == 'I' ? d->cur : d->prev, sizeof d->prev2);
	memcpy(d->prev, d->cur, sizeof d->prev);
	d->have_main = d->have_main < 2 ? d->have_main + 1 : 2;
	d->frames++;
	if (d->cb)
		d->cb(d, type, d->ctx);
}

/* one frame at buf[pos]: bytes used, NEED or CORRUPT */
static int one_frame(bbdec_t *d, size_t pos)
{
	rd_t r = { d->buf, pos + 1, d->len, 0, 0 };
	uint8_t c = d->buf[pos];
	int32_t tmp[BBD_MAXF];
	int t = def_index(c), res;

	if (c == 'E') {
		res = read_event(d, &r);
		if (res < 0)
			return res;
		if (d->ended) {
			d->events++;
			return (int)(r.p - pos);
		}
	} else if (t < 0 || !frame_start(d, c)) {
		return CORRUPT;
	} else {
		if (t == D_P)
			memcpy(tmp, d->cur, sizeof tmp);
		res = read_frame(d, t, &r, tmp);
		if (res < 0)
			return res;
	}
	/* the frame is good only if the next one starts right after it */
	if (r.p >= d->len)
		return NEED;
	if (!frame_start(d, d->buf[r.p]))
		return CORRUPT;

	switch (c) {
	case 'I':
	case 'P':
		if (c == 'P' && !d->have_main)
			break;                  /* no history: skip until an I frame */
		if (d->f_time >= 0 && d->have_main) {
			int32_t dt = (int32_t)((uint32_t)tmp[d->f_time] - (uint32_t)d->last_main_time);
			if (dt < 0 || dt > 10000000)
				return CORRUPT;         /* time going back or jumping: not a real frame */
		}
		memcpy(d->cur, tmp, sizeof d->cur);
		main_frame_done(d, (char)c);
		break;
	case 'S':
		memcpy(d->slow, tmp, sizeof d->slow);
		if (d->cb)
			d->cb(d, 'S', d->ctx);
		break;
	case 'G':
		memcpy(d->gps, tmp, sizeof d->gps);
		d->have_gps = 1;
		if (d->cb)
			d->cb(d, 'G', d->ctx);
		break;
	case 'H':
		memcpy(d->home, tmp, sizeof d->home);
		d->have_home = 1;
		if (d->cb)
			d->cb(d, 'H', d->ctx);
		break;
	case 'E':
		d->events++;
		break;
	}
	return (int)(r.p - pos);
}

void bbd_init(bbdec_t *d, bbd_frame_cb cb, void *ctx)
{
	memset(d, 0, sizeof *d);
	d->in_header = 1;
	d->p_step = 1;
	d->f_iter = d->f_time = d->f_vbat = d->f_amps = d->f_rssi = d->f_motor0 = -1;
	d->f_mode = d->f_gps_lat = d->f_gps_lon = -1;
	d->f_acc[0] = d->f_acc[1] = d->f_acc[2] = -1;
	d->acc_peak_sq = -1;
	d->cb = cb;
	d->ctx = ctx;
}

void bbd_feed(bbdec_t *d, const uint8_t *p, size_t n)
{
	while (n && !d->unsupported && !d->ended) {
		size_t room = BBD_BUF - d->len;
		size_t k = n < room ? n : room;
		memcpy(d->buf + d->len, p, k);
		d->len += k;
		p += k;
		n -= k;

		size_t pos = 0;
		while (pos < d->len && !d->unsupported && !d->ended) {
			if (d->in_header) {
				if (d->len - pos < 2)
					break;
				if (d->buf[pos] == 'H' && d->buf[pos + 1] == ' ') {
					uint8_t *nl = memchr(d->buf + pos, '\n', d->len - pos);
					if (!nl) {
						if (pos == 0 && d->len == BBD_BUF)
							unsupported(d, "header line too long");
						break;
					}
					char line[BBD_BUF];
					size_t l = (size_t)(nl - (d->buf + pos));
					memcpy(line, d->buf + pos, l);
					line[l] = '\0';
					header_line(d, line);
					pos += l + 1;
					continue;
				}
				header_done(d);
				continue;
			}
			int r = one_frame(d, pos);
			if (r == NEED) {
				if (pos == 0 && d->len == BBD_BUF) {    /* cannot be a frame: skip */
					d->corrupt++;
					d->have_main = 0;
					pos = 1;
				}
				break;
			}
			if (r == CORRUPT) {
				d->corrupt++;
				d->have_main = 0;
				/* resync: the next I frame */
				uint8_t *i = memchr(d->buf + pos + 1, 'I', d->len - pos - 1);
				pos = i ? (size_t)(i - d->buf) : d->len;
				continue;
			}
			pos += (size_t)r;
		}
		memmove(d->buf, d->buf + pos, d->len - pos);
		d->len -= pos;
	}
}

static int have(const bbdec_t *d, int f) { return f >= 0 && d->frames > 0; }

int bbd_volts(const bbdec_t *d, float *v)
{
	if (!have(d, d->f_vbat))
		return 0;
	/* Betaflight 4.0+ logs 0.01 V, older 0.1 V */
	*v = d->cur[d->f_vbat] / (d->bf_major && d->bf_major < 4 ? 10.0f : 100.0f);
	return 1;
}

int bbd_amps(const bbdec_t *d, float *a)
{
	if (!have(d, d->f_amps))
		return 0;
	*a = d->cur[d->f_amps] / 100.0f;
	return 1;
}

int bbd_rssi(const bbdec_t *d, int *r)
{
	if (!have(d, d->f_rssi))
		return 0;
	*r = d->cur[d->f_rssi];
	return 1;
}

int bbd_modes(const bbdec_t *d, uint32_t *f)
{
	if (d->f_mode < 0)
		return 0;
	*f = (uint32_t)d->slow[d->f_mode];
	return 1;
}

int bbd_acc_peak(bbdec_t *d, float g[3])
{
	if (d->acc_peak_sq < 0 || d->acc_1g <= 0)
		return 0;
	for (int i = 0; i < 3; i++)
		g[i] = (float)d->acc_peak[i] / (float)d->acc_1g;
	d->acc_peak_sq = -1;
	return 1;
}
