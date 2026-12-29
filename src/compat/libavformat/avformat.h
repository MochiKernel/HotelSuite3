/* The part of FFmpeg's libavformat that Affogato's movie player calls: ps5-kit's FFmpeg is made without it.
 * Behind it is src/runtime/webm.c, which reads WebM only: every movie of the game is VP9 in WebM, with no sound track. */
#pragma once
#include <libavcodec/avcodec.h>
#include <stdint.h>

#define AVSEEK_SIZE 0x10000
#define AVSEEK_FLAG_BACKWARD 1

typedef struct AVIOContext {
    unsigned char *buffer;
    int size, at, filled;
    int64_t end_of_buffer;          /* the file's position behind what is in the buffer */
    void *opaque;
    int (*read)(void *opaque, uint8_t *buf, int size);
    int64_t (*seek)(void *opaque, int64_t offset, int whence);
} AVIOContext;

typedef struct AVStream {
    int index;
    AVCodecParameters *codecpar;
    AVRational time_base, avg_frame_rate;
    enum AVDiscard discard;
    uint64_t number;                /* the track's in the file */
} AVStream;

typedef struct AVFormatContext {
    AVIOContext *pb;
    unsigned nb_streams;
    AVStream **streams;
    int64_t duration;               /* microseconds */
    int64_t size, first_cluster, cluster_time;
} AVFormatContext;

AVIOContext *avio_alloc_context(unsigned char *buffer, int size, int write, void *opaque,
                                int (*read)(void *, uint8_t *, int), int (*unused)(void *, const uint8_t *, int),
                                int64_t (*seek)(void *, int64_t, int));
void avio_context_free(AVIOContext **io);
AVFormatContext *avformat_alloc_context(void);
void avformat_free_context(AVFormatContext *f);
int avformat_open_input(AVFormatContext **f, const char *url, const void *format, void *options);
void avformat_close_input(AVFormatContext **f);
static inline int avformat_find_stream_info(AVFormatContext *f, void *options) { (void)options; return f->nb_streams ? 0 : AVERROR_INVALIDDATA; }
int av_read_frame(AVFormatContext *f, AVPacket *packet);
/* To the last key frame at or before the time (microseconds; stream -1, backward: the only way the player asks). */
int av_seek_frame(AVFormatContext *f, int stream, int64_t time, int flags);
