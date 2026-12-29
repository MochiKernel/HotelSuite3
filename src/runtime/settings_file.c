#include "settings_file.h"
#include "log.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct file { char path[400], *data; size_t size; unsigned version, written; } files[4];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER;
static int running;
static struct added { struct added *next; size_t size; char path[400], data[]; } *added, **added_end = &added;
static int adding;

static struct file *find(const char *path) {      /* or a free one; with the lock held */
    for (size_t i = 0; i < sizeof files / sizeof *files; i++)
        if (!files[i].path[0] || !strcmp(files[i].path, path)) return &files[i];
    return NULL;
}
static size_t left(void) {
    size_t n = 0;
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) n += files[i].version != files[i].written;
    return n + (added || adding);
}
static int write_file(const char *path, const char *data, size_t size) {      /* whole or not at all */
    char to[400], tmp[410];
    snprintf(to, sizeof to, "%s", path);
    for (char *p = to; *p; p++) if (*p == '\\') *p = '/';      /* Affogato's are Windows paths */
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(data, 1, size, f) == size;
    if (f && fclose(f)) ok = 0;
    if (ok && !rename(tmp, to)) return 1;
    if (f) unlink(tmp);
    return 0;
}
static void add_all(struct added *a) {      /* a file stays open as long as the next piece is for it too */
    FILE *f = NULL;
    for (struct added *next; a; a = next) {
        if (!f) f = fopen(a->path, "ab");
        if (!f || fwrite(a->data, 1, a->size, f) != a->size) lm3_log("settings: %s could not be added to", a->path);
        next = a->next;
        if (f && (!next || strcmp(next->path, a->path))) fclose(f), f = NULL;
        free(a);
    }
}
static void *writer(void *unused) {
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!left()) pthread_cond_wait(&more, &lock);
        if (added) {
            struct added *a = added;
            added = NULL, added_end = &added, adding = 1;
            pthread_mutex_unlock(&lock);
            add_all(a);
            pthread_mutex_lock(&lock);
            adding = 0;
        }
        for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
            struct file *f = &files[i];
            if (f->version == f->written) continue;
            const unsigned version = f->version;      /* what was saved in between is only written once, as it is now */
            const size_t size = f->size;
            char *data = malloc(size + 1);
            if (data) memcpy(data, f->data, size);
            pthread_mutex_unlock(&lock);
            const int ok = data && write_file(f->path, data, size);      /* the path never changes */
            free(data);
            if (!ok) lm3_log("settings: %s could not be written", f->path);
            pthread_mutex_lock(&lock);
            f->written = version;
        }
    }
    return NULL;
}

static int start(void) {
    pthread_t thread;
    if (!running) {
        running = !pthread_create(&thread, NULL, writer, NULL);
        if (running) pthread_detach(thread);
    }
    return running;
}
void lm3_append(const char *path, const void *data, size_t size) {
    struct added *a = malloc(sizeof *a + size);
    if (!a) return;
    snprintf(a->path, sizeof a->path, "%s", path);
    for (char *p = a->path; *p; p++) if (*p == '\\') *p = '/';
    a->next = NULL, a->size = size;
    memcpy(a->data, data, size);
    pthread_mutex_lock(&lock);
    if (start()) *added_end = a, added_end = &a->next, a = NULL;
    pthread_cond_signal(&more);
    pthread_mutex_unlock(&lock);
    free(a);
}

int lm3_settings_save(const char *path, const char *data, size_t size) {
    int ok = 0;
    char *copy = malloc(size + 1);
    pthread_mutex_lock(&lock);
    struct file *f = strlen(path) < sizeof files->path ? find(path) : NULL;
    if (copy && f && start()) {
        memcpy(copy, data, size), copy[size] = 0;
        free(f->data);
        strcpy(f->path, path);
        f->data = copy, f->size = size, f->version++;
        copy = NULL, ok = 1;
        pthread_cond_signal(&more);
    }
    pthread_mutex_unlock(&lock);
    free(copy);
    return ok;
}

char *lm3_settings_load(const char *path, size_t *size) {
    char *copy = NULL;
    pthread_mutex_lock(&lock);
    const struct file *f = find(path);
    if (f && f->data && (copy = malloc(f->size + 1))) memcpy(copy, f->data, (*size = f->size) + 1);
    pthread_mutex_unlock(&lock);
    return copy;
}

size_t lm3_settings_drain(int milliseconds) {
    for (;; milliseconds -= 10) {
        size_t n = 1;
        if (!pthread_mutex_trylock(&lock)) {      /* never wait for it: the program may be ending in a crash */
            n = left();
            pthread_mutex_unlock(&lock);
        }
        if (!n || milliseconds <= 0) return n;
        usleep(10000);
    }
}
