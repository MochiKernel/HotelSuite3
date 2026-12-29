/* ps5-kit's FFmpeg has neither libswresample nor a sound decoder, and the game's movies have no sound track. */
#pragma once
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
#include <errno.h>
#include <stdint.h>

typedef struct SwrContext SwrContext;
static inline int swr_alloc_set_opts2(SwrContext **s, const AVChannelLayout *ol, enum AVSampleFormat of, int orate,
                                      const AVChannelLayout *il, enum AVSampleFormat f, int irate, int level, void *log) {
    (void)ol; (void)of; (void)orate; (void)il; (void)f; (void)irate; (void)level; (void)log;
    *s = 0;
    return AVERROR(ENOSYS);
}
static inline int swr_init(SwrContext *s) { (void)s; return AVERROR(ENOSYS); }
static inline void swr_free(SwrContext **s) { *s = 0; }
static inline int swr_convert(SwrContext *s, uint8_t *const *out, int no, const uint8_t *const *in, int ni) {
    (void)s; (void)out; (void)no; (void)in; (void)ni;
    return AVERROR(ENOSYS);
}
