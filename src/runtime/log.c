/* The logs, for bug reports. From the log_hle.c of the other recomp projects, with a second file and stdout as well as stderr.

   log.txt          this session          log.old.txt    its earlier part, once log.txt has reached LOG_MAX
   log.prev.txt     the session before, so a restart after a crash does not lose its log
   shader_miss.log  one line for each shader that had to be left out or replaced (shader_fallback.c)

   One file write can take about 60 ms on the console, so no game thread touches a file: lines go into memory, and one
   thread writes them out once a second. Affogato reports with printf, so stdout and stderr go through a pipe into log.txt. */
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef VERSION
#define VERSION "dev"
#endif
#define LOG_DIR "/data/lm3recomp"
#ifndef LOG_MAX
#define LOG_MAX (4 << 20)   /* bytes per file */
#endif
#define BUFFER (1 << 20)

struct log {
    const char *name;
    int file;
    size_t used, written;
    unsigned lost;          /* lines dropped because the buffer was full */
    char buffer[BUFFER];
};
static struct log text = {.name = "log", .file = -1}, miss = {.name = "shader_miss", .file = -1};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;        /* buffer, used, lost */
static pthread_mutex_t file_lock = PTHREAD_MUTEX_INITIALIZER;   /* file, written, out; taken before `lock` */
static char out[BUFFER], folder[256];
static int pipe_end = -1;
static struct timespec begin;
void (*lm3_log_each_second)(void);

/* Never wait forever: a crash handler may run on a thread that holds the lock. */
static int lock_soon(pthread_mutex_t *m) {
    for (int i = 0; i < 100; i++) {
        if (!pthread_mutex_trylock(m)) return 1;
        usleep(1000);
    }
    return 0;
}

static void add(struct log *log, const char *line, size_t n) {
    char stamp[24];
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const long ms = (now.tv_sec - begin.tv_sec) * 1000L + (now.tv_nsec - begin.tv_nsec) / 1000000L;
    const size_t s = (size_t)snprintf(stamp, sizeof stamp, "%6ld.%03ld ", ms / 1000, ms % 1000);
    if (!lock_soon(&lock)) return;
    if (log->used + s + n + 1 > sizeof log->buffer) log->lost++;
    else {
        memcpy(log->buffer + log->used, stamp, s);
        memcpy(log->buffer + log->used + s, line, n);
        log->used += s + n;
        log->buffer[log->used++] = '\n';
    }
    pthread_mutex_unlock(&lock);
}

static void add_format(struct log *log, const char *fmt, va_list ap) {
    char line[900];
    int n = vsnprintf(line, sizeof line, fmt, ap);
    if (n < 0) return;
    if (n >= (int)sizeof line) n = sizeof line - 1;
    add(log, line, (size_t)n);
}
void lm3_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    add_format(&text, fmt, ap);
    va_end(ap);
}
void lm3_log_miss(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    add_format(&miss, fmt, ap);
    va_end(ap);
}

static const char *path_of(char path[320], const struct log *log, const char *end) {
    snprintf(path, 320, "%s/%s%s", folder, log->name, end);
    return path;
}
static const char *end_of(const struct log *log) { return log == &text ? ".txt" : ".log"; }

static void open_new(struct log *log) {
    char path[320];
    log->file = open(path_of(path, log, end_of(log)), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    log->written = 0;
}

static void put(struct log *log, const char *from, size_t n) {
    while (log->file >= 0 && n) {
        const ssize_t k = write(log->file, from, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return;   /* disk full: keep playing without a log */
        from += k, n -= (size_t)k, log->written += (size_t)k;
    }
}

static void flush(struct log *log) {
    if (!lock_soon(&file_lock)) return;
    if (lock_soon(&lock)) {
        const size_t n = log->used;
        const unsigned missing = log->lost;
        memcpy(out, log->buffer, n);
        log->used = 0, log->lost = 0;
        pthread_mutex_unlock(&lock);
        if (log->file >= 0 && log->written && log->written + n > LOG_MAX) {
            char from[320], to[320];
            close(log->file);
            rename(path_of(from, log, end_of(log)), path_of(to, log, log == &text ? ".old.txt" : ".old.log"));
            open_new(log);
        }
        put(log, out, n);
        if (missing) {
            char note[64];
            put(log, note, (size_t)snprintf(note, sizeof note, "(%u lines lost: buffer full)\n", missing));
        }
    }
    pthread_mutex_unlock(&file_lock);
}

static void *writer(void *unused) {
    (void)unused;
    for (;;) {
        for (int i = 0; i < 10; i++) {   /* once a second, earlier when a buffer fills up */
            usleep(100000);
            pthread_mutex_lock(&lock);
            const int full = text.used > BUFFER / 4 || miss.used > BUFFER / 4;
            pthread_mutex_unlock(&lock);
            if (full) break;
        }
        if (lm3_log_each_second) lm3_log_each_second();
        flush(&text);
        flush(&miss);
    }
    return NULL;
}

static void *reader(void *unused) {
    (void)unused;
    char in[512], line[900];
    size_t n = 0;
    for (;;) {
        const ssize_t got = read(pipe_end, in, sizeof in);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        for (ssize_t i = 0; i < got; i++) {
            if (in[i] != '\n') line[n++] = in[i];
            if (in[i] != '\n' && n < sizeof line) continue;
            if (n) add(&text, line, n);
            n = 0;
        }
    }
    return NULL;
}

void lm3_log_finish(int code) {
    fflush(stdout);
    fflush(stderr);
    usleep(50000);   /* let the reader take what is still in the pipe */
    lm3_log("the program ends with code %d", code);
    flush(&text);
    flush(&miss);
}

int lm3_log_start(const char *dir) {
    char from[320], to[320];
    pthread_t thread;
    int ends[2];
    clock_gettime(CLOCK_MONOTONIC, &begin);
    snprintf(folder, sizeof folder, "%s", dir ? dir : LOG_DIR);
    mkdir(folder, 0777);
    rename(path_of(from, &text, ".txt"), path_of(to, &text, ".prev.txt"));
    rename(path_of(from, &miss, ".log"), path_of(to, &miss, ".prev.log"));
    unlink(path_of(from, &text, ".old.txt"));
    unlink(path_of(from, &miss, ".old.log"));
    open_new(&text);
    open_new(&miss);
    if (text.file < 0 || pthread_create(&thread, NULL, writer, NULL)) return -1;
    pthread_detach(thread);
    lm3_log("lm3recomp " VERSION ", built on Affogato, Hotel Luigi and ps5-kit");

    if (pipe(ends)) return -1;
    FILE *stream = fdopen(ends[1], "w");
    if (!stream) return close(ends[0]), close(ends[1]), -1;
    pipe_end = ends[0];
    if (pthread_create(&thread, NULL, reader, NULL)) return fclose(stream), close(ends[0]), -1;
    pthread_detach(thread);
    setvbuf(stream, NULL, _IOLBF, 0);
    fflush(stdout);
    fflush(stderr);
    stdout = stderr = stream;   /* the console refuses dup2, so the streams move and descriptors 1 and 2 do not */
    return 0;
}
