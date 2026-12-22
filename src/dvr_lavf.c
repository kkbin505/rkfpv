/*
 * DVR writer for boards with FFmpeg (ZERO 3W: Radxa OS's libavformat 59):
 * the counterpart of dvr_rkmuxer.c on the Luckfox boards, same files.
 *
 *   .mp4: fragmented MP4, a fragment per keyframe (frag_keyframe +
 *         empty_moov), so a file cut by a power loss still plays up to its
 *         last keyframe, like rkmuxer's;
 *   .ts:  MPEG-TS.
 *
 * The frames are H.265 Annex-B, whole frames, the first one a keyframe with
 * VPS / SPS / PPS (dvr.c starts every file at a keyframe; the encoders send
 * the parameter sets with every IDR). MP4 needs them before its header
 * (hvcC), so the header is written with the first frame. libavformat turns
 * the Annex-B frames into length-prefixed ones for MP4 itself.
 *
 * Output goes through our own file descriptor (a write-only AVIOContext):
 * flush() pushes it to the card with fdatasync and drops the written pages
 * from the page cache, as the Luckfox writer does, so a long recording does
 * not crowd out the RAM.
 */
#define _GNU_SOURCE
#include "dvr.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <libavformat/avformat.h>
#include <libavutil/mathematics.h>

#define IO_BUF (256 * 1024)

struct lavf {
	AVFormatContext *fc;
	AVStream *st;
	AVPacket *pkt;
	int fd;
	int header;             /* avformat_write_header done */
	int64_t pts0;           /* first frame's pts (us): the file starts at 0 */
	int64_t last_pts;
	off_t synced;           /* bytes already dropped from the cache */
	off_t written;
};

/* FFmpeg 5.x: a non-const buffer (const from 6.1) */
static int io_write(void *opaque, uint8_t *buf, int len)
{
	struct lavf *l = opaque;
	int done = 0;
	while (done < len) {
		ssize_t n = write(l->fd, buf + done, (size_t)(len - done));
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return AVERROR(errno);
		}
		done += (int)n;
	}
	l->written += len;
	return len;
}

static void lavf_free(struct lavf *l)
{
	if (!l)
		return;
	if (l->fc) {
		if (l->fc->pb) {
			av_freep(&l->fc->pb->buffer);
			avio_context_free(&l->fc->pb);
		}
		avformat_free_context(l->fc);
	}
	av_packet_free(&l->pkt);
	if (l->fd >= 0)
		close(l->fd);
	free(l);
}

static void *lavf_open(const char *path, const dvr_stream_info *info)
{
	struct lavf *l = calloc(1, sizeof *l);
	if (!l)
		return NULL;
	l->fd = -1;
	av_log_set_level(AV_LOG_ERROR);
	if (avformat_alloc_output_context2(&l->fc, NULL, info->ts ? "mpegts" : "mp4", NULL) < 0 || !l->fc)
		goto fail;
	l->st = avformat_new_stream(l->fc, NULL);
	l->pkt = av_packet_alloc();
	if (!l->st || !l->pkt)
		goto fail;
	AVCodecParameters *p = l->st->codecpar;
	p->codec_type = AVMEDIA_TYPE_VIDEO;
	p->codec_id = AV_CODEC_ID_HEVC;
	p->codec_tag = info->ts ? 0 : MKTAG('h', 'v', 'c', '1');
	p->width = info->width;
	p->height = info->height;
	p->bit_rate = (int64_t)info->bitrate_kbps * 1000;
	l->st->time_base = (AVRational){ 1, 90000 };
	l->st->avg_frame_rate = (AVRational){ info->fps, 1 };
	l->st->r_frame_rate = l->st->avg_frame_rate;

	l->fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (l->fd < 0) {
		fprintf(stderr, "dvr: %s: %s\n", path, strerror(errno));
		goto fail;
	}
	uint8_t *buf = av_malloc(IO_BUF);
	if (!buf)
		goto fail;
	l->fc->pb = avio_alloc_context(buf, IO_BUF, 1, l, NULL, io_write, NULL);
	if (!l->fc->pb) {
		av_free(buf);
		goto fail;
	}
	l->fc->pb->seekable = 0;
	l->pts0 = -1;
	return l;
fail:
	if (l->fd >= 0)
		unlink(path);
	lavf_free(l);
	return NULL;
}

/* position of the next 00 00 01 at or after i, len if none */
static size_t next_sc(const uint8_t *f, size_t len, size_t i)
{
	for (; i + 2 < len; i++)
		if (f[i] == 0 && f[i + 1] == 0 && f[i + 2] == 1)
			return i;
	return len;
}

/* the VPS / SPS / PPS NAL units (types 32..34) of an Annex-B frame, with
 * 4-byte start codes, into out; returns the length */
static size_t param_sets(const uint8_t *f, size_t len, uint8_t *out, size_t cap)
{
	size_t n = 0;
	for (size_t i = next_sc(f, len, 0); i < len;) {
		size_t s = i + 3, next = next_sc(f, len, s), e = next;
		while (e > s && f[e - 1] == 0)  /* trailing zeros: the next 4-byte start code */
			e--;
		int type = e > s ? (f[s] >> 1) & 0x3f : -1;
		if (type >= 32 && type <= 34 && n + 4 + (e - s) <= cap) {
			memcpy(out + n, "\0\0\0\1", 4);
			memcpy(out + n + 4, f + s, e - s);
			n += 4 + (e - s);
		}
		i = next;
	}
	return n;
}

static int lavf_write(void *h, const uint8_t *frame, size_t len, int64_t pts_us, int key)
{
	struct lavf *l = h;
	if (!l->header) {
		uint8_t ps[1024];
		size_t n = param_sets(frame, len, ps, sizeof ps);
		if (n) {
			AVCodecParameters *p = l->st->codecpar;
			p->extradata = av_mallocz(n + AV_INPUT_BUFFER_PADDING_SIZE);
			if (!p->extradata)
				return -1;
			memcpy(p->extradata, ps, n);
			p->extradata_size = (int)n;
		} else if (!l->st->codecpar->extradata)
			fprintf(stderr, "dvr: first frame has no VPS/SPS/PPS, the file may not play\n");
		AVDictionary *o = NULL;
		av_dict_set(&o, "movflags", "frag_keyframe+empty_moov+default_base_moof", 0);
		int r = avformat_write_header(l->fc, &o);
		av_dict_free(&o);
		if (r < 0) {
			fprintf(stderr, "dvr: container header: %s\n", av_err2str(r));
			return -1;
		}
		l->header = 1;
	}
	if (l->pts0 < 0)
		l->pts0 = pts_us;
	int64_t t = pts_us - l->pts0;
	if (t <= l->last_pts && l->last_pts)   /* never backwards: muxers refuse it */
		t = l->last_pts + 1;
	l->last_pts = t;
	av_packet_unref(l->pkt);
	l->pkt->data = (uint8_t *)frame;
	l->pkt->size = (int)len;
	l->pkt->stream_index = 0;
	l->pkt->pts = l->pkt->dts = av_rescale_q(t, (AVRational){ 1, 1000000 }, l->st->time_base);
	l->pkt->flags = key ? AV_PKT_FLAG_KEY : 0;
	int r = av_write_frame(l->fc, l->pkt);
	l->pkt->data = NULL;
	l->pkt->size = 0;
	if (r < 0) {
		fprintf(stderr, "dvr: write: %s\n", av_err2str(r));
		return -1;
	}
	return 0;
}

static void lavf_flush(void *h)
{
	struct lavf *l = h;
	if (l->fc->pb)
		avio_flush(l->fc->pb);
	if (l->written > l->synced) {
		fdatasync(l->fd);
		posix_fadvise(l->fd, 0, 0, POSIX_FADV_DONTNEED);
		l->synced = l->written;
	}
}

static void lavf_close(void *h)
{
	struct lavf *l = h;
	if (!l)
		return;
	if (l->header)
		av_write_trailer(l->fc);
	lavf_flush(l);
	lavf_free(l);
}

static long long lavf_free_mb(const char *dir)
{
	struct statvfs s;
	if (statvfs(dir, &s))
		return -1;
	return (long long)s.f_bavail * s.f_frsize / (1024 * 1024);
}

static long long lavf_total_mb(const char *dir)
{
	struct statvfs s;
	if (statvfs(dir, &s))
		return -1;
	return (long long)s.f_blocks * s.f_frsize / (1024 * 1024);
}

const dvr_writer dvr_lavf = {
	.open = lavf_open,
	.write = lavf_write,
	.flush = lavf_flush,
	.close = lavf_close,
	.free_mb = lavf_free_mb,
	.total_mb = lavf_total_mb,
};
