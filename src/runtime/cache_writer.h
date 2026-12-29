#ifndef LM3_CACHE_WRITER_H
#define LM3_CACHE_WRITER_H
#include <stddef.h>

/* The shader cache. A path is <cache folder>/<spv or stage>/<name>; the first one says where the folder is. Any thread. */
/* Writes (or adds to) a piece later, on a thread of its own. The data is copied, and can be read back at once. */
void lm3_cache_put(const char *path, int append, const void *data, size_t size);
/* The piece, to be freed by the caller; NULL when there is none. */
void *lm3_cache_get(const char *path, size_t *size);
/* Waits until everything is written, but not longer than this. Returns the pieces still to write. */
size_t lm3_cache_drain(int milliseconds);

/* What a new shader costs. begin() on the thread that makes it, then after each step what the time since went to. */
enum { LM3_LOOK, LM3_TRANSLATE, LM3_COMPILE, LM3_STEPS };
void lm3_cost_begin(void);
void lm3_cost(int step);
/* One line in log.txt when shaders were made or pieces written since the last one. */
void lm3_cost_report(void);
#endif
