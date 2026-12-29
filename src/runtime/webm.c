/* A reader of WebM files (Matroska, RFC 9559) behind the few libavformat functions the movie player calls. */
#include <libavformat/avformat.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

enum { EBML = 0x1a45dfa3, SEGMENT = 0x18538067, INFO = 0x1549a966, SCALE = 0x2ad7b1, DURATION = 0x4489,
       TRACKS = 0x1654ae6b, TRACK = 0xae, NUMBER = 0xd7, TYPE = 0x83, CODEC = 0x86, PRIVATE = 0x63a2, FRAME_NS = 0x23e383,
       VIDEO = 0xe0, WIDTH = 0xb0, HEIGHT = 0xba, AUDIO = 0xe1, RATE = 0xb5, CHANNELS = 0x9f,
       CLUSTER = 0x1f43b675, CLUSTER_TIME = 0xe7, SIMPLE_BLOCK = 0xa3, GROUP = 0xa0, BLOCK = 0xa1, REFERENCE = 0xfb };
#define MOST_TRACKS 8

/* ---- bytes */
AVIOContext *avio_alloc_context(unsigned char *buffer, int size, int write, void *opaque, int (*read)(void *, uint8_t *, int),
                                int (*unused)(void *, const uint8_t *, int), int64_t (*seek)(void *, int64_t, int)) {
    (void)write; (void)unused;
    AVIOContext *io = av_mallocz(sizeof *io);
    if (io) io->buffer = buffer, io->size = size, io->opaque = opaque, io->read = read, io->seek = seek;
    return io;
}
void avio_context_free(AVIOContext **io) { av_freep(io); }

static int64_t tell(AVFormatContext *f) { return f->pb->end_of_buffer - f->pb->filled + f->pb->at; }
static int go(AVFormatContext *f, int64_t to) {
    AVIOContext *io = f->pb;
    int64_t start = io->end_of_buffer - io->filled;
    if (to >= start && to <= io->end_of_buffer) { io->at = (int)(to - start); return 0; }
    if (to < 0 || to > f->size || io->seek(io->opaque, to, SEEK_SET) < 0) return AVERROR(EIO);
    io->at = io->filled = 0, io->end_of_buffer = to;
    return 0;
}
static int take(AVFormatContext *f, void *to, int64_t n) {
    AVIOContext *io = f->pb;
    for (uint8_t *out = to; n > 0;) {
        if (io->at == io->filled) {
            int got = io->read(io->opaque, io->buffer, io->size);
            io->at = io->filled = 0;
            if (got <= 0) return got ? got : AVERROR_EOF;
            io->filled = got, io->end_of_buffer += got;
        }
        int k = io->filled - io->at < n ? io->filled - io->at : (int)n;
        memcpy(out, io->buffer + io->at, k);
        io->at += k, out += k, n -= k;
    }
    return 0;
}

/* ---- elements */
typedef struct { uint32_t id; int64_t at, end; int unknown; } Element;      /* at: of what is in it */

/* A number whose first byte tells its length. With its marker for an id, without it for a size. -1 when all its bits are set. */
static int number(AVFormatContext *f, int most, int marker, int64_t *v) {
    uint8_t b;
    int r = take(f, &b, 1), n = 1;
    if (r < 0) return r;
    while (n <= most && !(b & (0x100 >> n))) n++;
    if (n > most) return AVERROR_INVALIDDATA;
    uint64_t x = marker ? b : b & ((0x100 >> n) - 1);
    for (int i = 1; i < n; i++) {
        if ((r = take(f, &b, 1)) < 0) return r;
        x = x << 8 | b;
    }
    *v = !marker && x == (1ull << 7 * n) - 1 ? -1 : (int64_t)x;
    return n;
}
static int element(AVFormatContext *f, int64_t limit, Element *e) {
    int64_t id, size;
    if (tell(f) >= limit) return AVERROR_EOF;
    int r = number(f, 4, 1, &id);
    if (r < 0 || (r = number(f, 8, 0, &size)) < 0) return r;
    e->id = (uint32_t)id, e->at = tell(f), e->unknown = size < 0;
    if (size > limit - e->at) return AVERROR_INVALIDDATA;
    e->end = size < 0 ? limit : e->at + size;
    return 0;
}
static uint64_t whole(AVFormatContext *f, const Element *e) {
    uint8_t b[8];
    uint64_t v = 0;
    int n = (int)(e->end - e->at);
    if (n > 8 || take(f, b, n) < 0) return 0;
    for (int i = 0; i < n; i++) v = v << 8 | b[i];
    return v;
}
static double real(AVFormatContext *f, const Element *e) {
    union { uint64_t i; double d; } v = {whole(f, e)};
    union { uint32_t i; float f; } s = {(uint32_t)v.i};
    return e->end - e->at == 4 ? s.f : e->end - e->at == 8 ? v.d : 0;
}

/* ---- the file's head */
static enum AVCodecID codec_of(const char *name) {
    static const struct { const char *name; enum AVCodecID id; } known[] = {
        {"V_VP8", AV_CODEC_ID_VP8}, {"V_VP9", AV_CODEC_ID_VP9}, {"V_AV1", AV_CODEC_ID_AV1}, {"V_MPEG4/ISO/AVC", AV_CODEC_ID_H264},
        {"A_VORBIS", AV_CODEC_ID_VORBIS}, {"A_OPUS", AV_CODEC_ID_OPUS}, {"A_AAC", AV_CODEC_ID_AAC}};
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) if (!strcmp(name, known[i].name)) return known[i].id;
    return AV_CODEC_ID_NONE;
}
static int track(AVFormatContext *f, const Element *top) {
    if (f->nb_streams == MOST_TRACKS) return 0;
    AVStream *s = av_mallocz(sizeof *s);
    if (!s || !(s->codecpar = avcodec_parameters_alloc())) { av_free(s); return AVERROR(ENOMEM); }
    s->index = (int)f->nb_streams;
    f->streams[f->nb_streams++] = s;
    AVCodecParameters *c = s->codecpar;
    Element e;
    int r;
    while ((r = element(f, top->end, &e)) == 0) {
        if (e.id == VIDEO || e.id == AUDIO) continue;                        /* what is in them has ids of its own */
        if (e.id == NUMBER) s->number = whole(f, &e);
        else if (e.id == TYPE) { uint64_t t = whole(f, &e); c->codec_type = t == 1 ? AVMEDIA_TYPE_VIDEO : t == 2 ? AVMEDIA_TYPE_AUDIO : AVMEDIA_TYPE_UNKNOWN; }
        else if (e.id == WIDTH) c->width = (int)whole(f, &e);
        else if (e.id == HEIGHT) c->height = (int)whole(f, &e);
        else if (e.id == RATE) c->sample_rate = (int)real(f, &e);
        else if (e.id == CHANNELS) av_channel_layout_default(&c->ch_layout, (int)whole(f, &e));
        else if (e.id == FRAME_NS) { uint64_t ns = whole(f, &e); if (ns && ns < INT32_MAX) av_reduce(&s->avg_frame_rate.num, &s->avg_frame_rate.den, 1000000000, (int64_t)ns, 1 << 30); }
        else if (e.id == CODEC) {
            char name[32] = "";
            if (e.end - e.at < (int64_t)sizeof name && (r = take(f, name, e.end - e.at)) < 0) return r;
            c->codec_id = codec_of(name);
        } else if (e.id == PRIVATE && !c->extradata && e.end - e.at < 1 << 20) {
            if (!(c->extradata = av_mallocz((size_t)(e.end - e.at) + AV_INPUT_BUFFER_PADDING_SIZE))) return AVERROR(ENOMEM);
            c->extradata_size = (int)(e.end - e.at);
            if ((r = take(f, c->extradata, e.end - e.at)) < 0) return r;
        }
        if ((r = go(f, e.end)) < 0) return r;
    }
    return r == AVERROR_EOF ? 0 : r;
}
static int head(AVFormatContext *f) {
    Element top, e, in;
    uint64_t scale = 1000000;
    double length = 0;
    int r;
    if ((r = element(f, f->size, &top)) < 0) return r;
    if (top.id != EBML || top.unknown || (r = go(f, top.end)) < 0) return AVERROR_INVALIDDATA;
    if ((r = element(f, f->size, &top)) < 0) return r;
    if (top.id != SEGMENT) return AVERROR_INVALIDDATA;
    f->size = top.end;                                                       /* nothing behind it is the movie's */
    for (;;) {
        int64_t at = tell(f);
        if ((r = element(f, top.end, &e)) < 0) return r;
        if (e.id == CLUSTER) { f->first_cluster = at; break; }
        if (e.unknown) return AVERROR_INVALIDDATA;
        if (e.id == INFO || e.id == TRACKS)
            while ((r = element(f, e.end, &in)) == 0) {
                if (in.id == SCALE) scale = whole(f, &in);
                else if (in.id == DURATION) length = real(f, &in);
                else if (in.id == TRACK && (r = track(f, &in)) < 0) return r;
                if ((r = go(f, in.end)) < 0) return r;
            }
        if ((r = go(f, e.end)) < 0) return r;
    }
    if (!scale || scale > INT32_MAX) return AVERROR_INVALIDDATA;
    double us = length * (double)scale / 1000;
    f->duration = us > 0 && us < 1e15 ? (int64_t)us : 0;
    for (unsigned i = 0; i < f->nb_streams; i++) av_reduce(&f->streams[i]->time_base.num, &f->streams[i]->time_base.den, (int64_t)scale, 1000000000, 1 << 30);
    return go(f, f->first_cluster);
}

/* ---- frames */
typedef struct { AVStream *stream; int64_t at, end, time; int key; } Frame;

/* The track, the time and the flags in front of a block's data. */
static int block(AVFormatContext *f, const Element *e, int simple, Frame *b) {
    int64_t n;
    uint8_t h[3];
    int r = number(f, 8, 0, &n);
    if (r < 0 || (r = take(f, h, 3)) < 0) return r;
    b->stream = NULL;
    for (unsigned i = 0; i < f->nb_streams; i++) if (f->streams[i]->number == (uint64_t)n) b->stream = f->streams[i];
    if (h[2] & 0x06) b->stream = NULL;                                       /* several frames in one block: sound only */
    b->at = tell(f), b->end = e->end, b->key = simple && h[2] & 0x80;
    b->time = f->cluster_time + (int16_t)(h[0] << 8 | h[1]);
    return b->at > b->end ? AVERROR_INVALIDDATA : 0;
}
/* The next block, not read yet. The file's position is then behind it. */
static int next(AVFormatContext *f, Frame *b) {
    Element e, in;
    int r;
    while ((r = element(f, f->size, &e)) == 0) {
        if (e.id == CLUSTER) continue;                                       /* into it */
        if (e.unknown) return AVERROR_INVALIDDATA;
        if (e.id == CLUSTER_TIME) f->cluster_time = (int64_t)whole(f, &e);
        b->stream = NULL;
        if (e.id == SIMPLE_BLOCK && (r = block(f, &e, 1, b)) < 0) return r;
        if (e.id == GROUP) {
            int refers = 0;
            while ((r = element(f, e.end, &in)) == 0) {
                if (in.id == BLOCK && (r = block(f, &in, 0, b)) < 0) return r;
                refers |= in.id == REFERENCE;
                if ((r = go(f, in.end)) < 0) return r;
            }
            if (r != AVERROR_EOF) return r;
            b->key = !refers;
        }
        if ((r = go(f, e.end)) < 0) return r;
        if (b->stream) return 0;
    }
    return r;
}
/* The game's movies do not say how many frames they have in a second: measured over the first ones. */
static int rates(AVFormatContext *f) {
    int64_t first[MOST_TRACKS], last[MOST_TRACKS];
    int n[MOST_TRACKS] = {0};
    Frame b;
    for (int i = 0; i < 60 && next(f, &b) >= 0; i++) {
        int s = b.stream->index;
        if (!n[s]++) first[s] = b.time;
        last[s] = b.time;
    }
    for (unsigned i = 0; i < f->nb_streams; i++) {
        AVStream *s = f->streams[i];
        if (!s->avg_frame_rate.den && n[i] > 1 && last[i] > first[i])
            av_reduce(&s->avg_frame_rate.num, &s->avg_frame_rate.den, (int64_t)(n[i] - 1) * s->time_base.den, (last[i] - first[i]) * s->time_base.num, 1 << 30);
    }
    f->cluster_time = 0;
    return go(f, f->first_cluster);
}

/* ---- the calls */
AVFormatContext *avformat_alloc_context(void) {
    AVFormatContext *f = av_mallocz(sizeof *f);
    if (f && !(f->streams = av_calloc(MOST_TRACKS, sizeof *f->streams))) av_freep(&f);
    return f;
}
void avformat_free_context(AVFormatContext *f) {
    if (!f) return;
    for (unsigned i = 0; i < f->nb_streams; i++) { avcodec_parameters_free(&f->streams[i]->codecpar); av_free(f->streams[i]); }
    av_free(f->streams);
    av_free(f);
}
void avformat_close_input(AVFormatContext **f) { avformat_free_context(*f); *f = NULL; }
int avformat_open_input(AVFormatContext **f, const char *url, const void *format, void *options) {
    (void)url; (void)format; (void)options;
    (*f)->size = (*f)->pb->seek((*f)->pb->opaque, 0, AVSEEK_SIZE);
    int r = head(*f);
    if (r >= 0) r = rates(*f);
    if (r < 0) avformat_close_input(f);                                      /* as FFmpeg's does */
    return r;
}

int av_read_frame(AVFormatContext *f, AVPacket *p) {
    Frame b;
    int r;
    do if ((r = next(f, &b)) < 0) return r; while (b.stream->discard >= AVDISCARD_ALL);
    int64_t behind = tell(f);
    if (b.end - b.at > INT32_MAX / 2) return AVERROR_INVALIDDATA;
    if ((r = av_new_packet(p, (int)(b.end - b.at))) < 0) return r;
    if ((r = go(f, b.at)) < 0 || (r = take(f, p->data, p->size)) < 0 || (r = go(f, behind)) < 0) { av_packet_unref(p); return r; }
    p->pts = p->dts = b.time;
    p->stream_index = b.stream->index;
    p->flags = b.key ? AV_PKT_FLAG_KEY : 0;
    return 0;
}
int av_seek_frame(AVFormatContext *f, int stream, int64_t time, int flags) {
    (void)stream; (void)flags;
    int64_t to = f->first_cluster, cluster = 0;
    int r = go(f, to);
    f->cluster_time = 0;
    while (r >= 0 && time > 0) {
        Frame b;
        int64_t at = tell(f);
        if ((r = next(f, &b)) < 0) break;                                    /* the end: the last key frame there is */
        if (b.stream->discard >= AVDISCARD_ALL || b.stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) continue;
        if (av_rescale_q(b.time, b.stream->time_base, (AVRational){1, 1000000}) > time) break;
        if (b.key) to = at, cluster = f->cluster_time;
    }
    if (r < 0 && r != AVERROR_EOF) return r;
    f->cluster_time = cluster;                                               /* a frame in a new cluster reads its time again */
    return go(f, to);
}
