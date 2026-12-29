/* The WebM reader: its packets for comparison with ffprobe's, seeking, and damaged files. The arguments are movies. */
#include "check.h"
#include <libavformat/avformat.h>
#include <string.h>

static uint8_t *file;
static int64_t file_size, at;
static int rd(void *o, uint8_t *b, int n) {
    (void)o;
    if (at >= file_size) return AVERROR_EOF;
    if (n > file_size - at) n = (int)(file_size - at);
    memcpy(b, file + at, n), at += n;
    return n;
}
static int64_t seek(void *o, int64_t to, int whence) { (void)o; return whence & AVSEEK_SIZE ? file_size : (at = to); }

static AVFormatContext *movie(void) {
    AVFormatContext *f = avformat_alloc_context();
    at = 0;
    f->pb = avio_alloc_context(av_malloc(65536), 65536, 0, NULL, rd, NULL, seek);
    AVIOContext *io = f->pb;
    if (avformat_open_input(&f, NULL, NULL, NULL) < 0) { CHECK(!f); av_freep(&io->buffer); avio_context_free(&io); }
    return f;
}
static void done(AVFormatContext *f) {
    AVIOContext *io = f->pb;
    avformat_close_input(&f);
    av_freep(&io->buffer);
    avio_context_free(&io);
}

int main(int argc, char **argv) {
    CHECK(argc > 1);
    AVPacket *p = av_packet_alloc();
    for (int i = 1; i < argc; i++) {
        FILE *in = fopen(argv[i], "rb");
        CHECK(in && !fseek(in, 0, SEEK_END));
        file_size = ftell(in), rewind(in);
        CHECK((file = malloc(file_size)) && fread(file, 1, file_size, in) == (size_t)file_size);
        fclose(in);
        AVFormatContext *f = movie();
        CHECK(f && f->nb_streams == 1 && (f->duration > 0 || i > 1));        /* the second is a live one, without its length */
        AVStream *s = f->streams[0];
        AVCodecParameters *c = s->codecpar;
        CHECK(c->codec_id == AV_CODEC_ID_VP9 && c->width > 0 && c->height > 0);
        CHECK(s->avg_frame_rate.den && av_q2d(s->avg_frame_rate) > 29 && av_q2d(s->avg_frame_rate) < 31);
        fprintf(stderr, "movie: %dx%d %.3f fps %.3f s\n", c->width, c->height, s->avg_frame_rate.den ? av_q2d(s->avg_frame_rate) : 0, f->duration / 1e6);

        /* every packet, and every picture */
        const AVCodec *codec = avcodec_find_decoder(c->codec_id);
        AVCodecContext *d = avcodec_alloc_context3(codec);
        AVFrame *picture = av_frame_alloc();
        CHECK(!avcodec_parameters_to_context(d, c) && !avcodec_open2(d, codec, NULL));
        int packets = 0, pictures = 0;
        int64_t last_key = 0, last = 0;
        while (av_read_frame(f, p) == 0) {
            printf("%lld,%d,%s\n", (long long)p->pts, p->size, p->flags & AV_PKT_FLAG_KEY ? "K" : "_");
            if (p->flags & AV_PKT_FLAG_KEY) last_key = p->pts;
            last = p->pts, packets++;
            if (i == 1) {
                CHECK(!avcodec_send_packet(d, p));
                while (!avcodec_receive_frame(d, picture)) { CHECK(picture->width == c->width && picture->height == c->height); pictures++; }
            }
            av_packet_unref(p);
        }
        avcodec_send_packet(d, NULL);
        while (i == 1 && !avcodec_receive_frame(d, picture)) pictures++;
        CHECK(packets && (i > 1 || pictures == packets));
        avcodec_free_context(&d);
        av_frame_free(&picture);

        /* to the start, as a movie that repeats; then to the last key frame, and past the end */
        CHECK(!av_seek_frame(f, -1, 0, AVSEEK_FLAG_BACKWARD) && !av_read_frame(f, p) && p->pts == 0 && p->flags & AV_PKT_FLAG_KEY);
        av_packet_unref(p);
        int64_t us = av_rescale_q(last, s->time_base, (AVRational){1, 1000000});
        for (int k = 0; k < 2; k++, us += 10000000) {
            CHECK(!av_seek_frame(f, -1, us, AVSEEK_FLAG_BACKWARD) && !av_read_frame(f, p) && p->pts == last_key && p->flags & AV_PKT_FLAG_KEY);
            av_packet_unref(p);
        }
        done(f);

        /* damaged: cut short, and with bytes changed. No crash, and an end */
        srand(1);
        int64_t whole = file_size;
        for (int k = 0; i == 1 && k < 300; k++) {
            uint8_t kept[8]; int64_t where[8];
            file_size = k < 100 ? whole * k / 100 : whole;
            for (int j = 0; j < 8; j++) where[j] = rand() % (k & 1 ? 600 : whole), kept[j] = file[where[j]], file[where[j]] = (uint8_t)rand();
            if ((f = movie())) {
                int n = 0;
                while (av_read_frame(f, p) == 0) { av_packet_unref(p); CHECK(++n < 1000000); }
                av_seek_frame(f, -1, 1000000, AVSEEK_FLAG_BACKWARD);
                done(f);
            }
            for (int j = 8; j--;) file[where[j]] = kept[j];
        }
        file_size = whole;
        free(file);
    }
    av_packet_free(&p);
    fprintf(stderr, "webm: ok\n");
}
