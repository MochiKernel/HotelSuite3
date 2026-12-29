/* The renderer's shader cache in two files instead of three small ones for every shader. Affogato asks for each by a path,
   and off Windows a fopen of a file that is not there reads the whole folder for the name in another case: with 26,000
   files that took half a second a shader, and creating files waited for it too.

   shaders.bin has the data one after the other; shaders.idx has a record for each piece, written after its data, the last
   one of a name wins. What a crash cuts off is not in the index or fails its check, and is only made again. The names are
   those of the old files ("spv/<hash>.spv"), which are still read where they are, and then put in here too.

   While the game runs, a write takes the PS5 up to a second, and whoever reads the same file waits for it (measured: 193 ms
   for a look). So after the first seconds shaders.bin is only read: what is new goes into new.bin and new.idx, together every
   few seconds, and stays in memory as well. The next start puts it at the end of shaders.bin. */
#include "cache_writer.h"
#include "log.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define WAITING_MAX ((size_t)64 << 20)   /* bytes; past that the caller waits */
#define BATCH ((size_t)4 << 20)
#define EVERY_MS 3000
#define BIN_ROOM ((uint64_t)64 << 20)    /* of new.bin: zeros, so that it does not grow during play */
#define IDX_ROOM ((uint64_t)1 << 20)
#ifndef EARLY_US
#define EARLY_US 15000000LL              /* so long writes are quick */
#endif
#define KEPT_MAX ((size_t)96 << 20)      /* written pieces in memory */
#define MAGIC 0x33434d4cu

enum { NOWHERE, PACKED, LOOSE };
struct record { char name[32]; uint64_t offset, sum; uint32_t size, magic; uint64_t check; };   /* check: of all before it */
struct piece { struct piece *next; struct entry *entry; size_t size; int written; char data[]; };
struct entry {
    char name[32];
    int where, store;
    uint64_t offset, sum;
    uint32_t size;
    struct piece *newest;                /* not written yet, or kept */
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER, room = PTHREAD_COND_INITIALIZER;
static struct entry **table;
static size_t slots, used;               /* slots: a power of two */
static struct piece *first, **last = &first;
static size_t waiting, bytes;            /* pieces not yet written, and their data */
static size_t kept;
static int opened, running;
static long long opened_at;
static struct store { int bin, idx; uint64_t bin_end, idx_end; } stores[2] = {{-1, -1, 0, 0}, {-1, -1, 0, 0}};      /* shaders.*, new.*; the ends of what is used */
static atomic_int hurry;
static char dir[300];

static atomic_llong step_us[LM3_STEPS], write_us, write_longest;
static atomic_uint shaders, files, failed;
static _Thread_local long long step_from;

static long long now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}
static uint64_t sum_of(const void *data, size_t size) {
    const char *p = data;
    uint64_t h = 0x9e3779b97f4a7c15ull ^ size, w;
    for (; size >= 8; p += 8, size -= 8) memcpy(&w, p, 8), h = (h ^ w) * 0x100000001b3ull, h ^= h >> 29;
    w = 0, memcpy(&w, p, size);
    h = (h ^ w) * 0x100000001b3ull;
    return h ^ h >> 32;
}
static int all(int file, void *data, size_t size, uint64_t at, int writing) {
    char *p = data;
    while (size) {
        const ssize_t n = writing ? pwrite(file, p, size, (off_t)at) : pread(file, p, size, (off_t)at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        p += n, at += (uint64_t)n, size -= (size_t)n;
    }
    return 1;
}

/* ---- the names; with the lock held ---- */
static struct entry **slot_of(const char *name) {
    size_t i = sum_of(name, strlen(name)) & (slots - 1);
    while (table[i] && strcmp(table[i]->name, name)) i = (i + 1) & (slots - 1);
    return &table[i];
}
static struct entry *find(const char *name) { return slots ? *slot_of(name) : NULL; }
static struct entry *find_or_add(const char *name) {
    if (used * 2 >= slots) {
        struct entry **old = table, **bigger = calloc(slots ? slots * 2 : 65536, sizeof *table);
        const size_t n = slots;
        if (!bigger) return NULL;
        table = bigger, slots = n ? n * 2 : 65536;
        for (size_t i = 0; i < n; i++) if (old[i]) *slot_of(old[i]->name) = old[i];
        free(old);
    }
    struct entry **at = slot_of(name);
    if (!*at && (*at = calloc(1, sizeof **at))) used++, strcpy((*at)->name, name);
    return *at;
}
static const char *name_in(const char *path) {      /* its last two parts */
    int slashes = 0;
    const char *p = path + strlen(path);
    while (p > path && (slashes += p[-1] == '/') < 2) p--;
    return slashes == 2 && strlen(p) < sizeof ((struct entry *)0)->name ? p : NULL;
}

static uint64_t size_of(int file) { struct stat st; return file >= 0 && !fstat(file, &st) ? (uint64_t)st.st_size : 0; }
static void make_room(int file, uint64_t end, uint64_t room) {      /* at least half of it, or all of it anew */
    static char zeros[1 << 20];
    uint64_t at = size_of(file);
    if (file < 0 || at >= end + room / 2) return;
    for (size_t n; at < end + room; at += n) {
        n = end + room - at < sizeof zeros ? (size_t)(end + room - at) : sizeof zeros;
        if (!all(file, zeros, n, at, 1)) return;      /* no space: the writer will say so */
    }
}
static void *writer(void *unused);
static size_t load(int which, const char *name, size_t *bad) {      /* returns the pieces that were not known */
    struct store *s = &stores[which];
    char at[400];
    size_t found = 0;
    snprintf(at, sizeof at, "%s%s.bin", dir, name), s->bin = open(at, O_RDWR | O_CREAT, 0666);
    snprintf(at, sizeof at, "%s%s.idx", dir, name), s->idx = open(at, O_RDWR | O_CREAT, 0666);
    const uint64_t bin_size = size_of(s->bin);
    const size_t n = (size_t)size_of(s->idx) / sizeof(struct record);
    struct record *r = malloc(n * sizeof *r + 1);
    if (r && n && all(s->idx, r, n * sizeof *r, 0, 0)) for (size_t i = 0; i < n; i++) {
        struct entry *e;
        if (!r[i].magic && !r[i].name[0]) continue;      /* room */
        if (r[i].magic != MAGIC || r[i].check != sum_of(&r[i], offsetof(struct record, check)) || r[i].name[31] ||
            r[i].offset > bin_size || r[i].size > bin_size - r[i].offset) { ++*bad; continue; }
        s->idx_end = (i + 1) * sizeof *r;      /* a bad one after the last good one is written over */
        if (r[i].offset + r[i].size > s->bin_end) s->bin_end = r[i].offset + r[i].size;
        if ((e = find_or_add(r[i].name))) found += e->where != PACKED, e->where = PACKED, e->store = which, e->offset = r[i].offset, e->size = r[i].size, e->sum = r[i].sum;
    }
    free(r);
    return found;
}
static void merge(void) {      /* new.* to the end of shaders.*; cut off in between, it is done again */
    struct store *to = &stores[0], *from = &stores[1];
    const size_t n = (size_t)from->idx_end / sizeof(struct record), size = (size_t)from->bin_end;
    if (!n || to->bin < 0 || to->idx < 0) return;
    char *data = malloc(size + 1);
    struct record *r = malloc(n * sizeof *r);
    size_t good = 0;
    if (data && r && all(from->bin, data, size, 0, 0) && all(from->idx, r, n * sizeof *r, 0, 0)) {
        for (size_t i = 0; i < n; i++) {
            if (r[i].magic != MAGIC || r[i].check != sum_of(&r[i], offsetof(struct record, check)) || r[i].offset + r[i].size > size) continue;
            r[good] = r[i];
            r[good].offset += to->bin_end;
            r[good].check = sum_of(&r[good], offsetof(struct record, check));
            good++;
        }
        if (all(to->bin, data, size, to->bin_end, 1) && all(to->idx, r, good * sizeof *r, to->idx_end, 1)) {
            for (size_t i = 0; i < good; i++) {
                struct entry *e = find(r[i].name);
                if (e) e->where = PACKED, e->store = 0, e->offset = r[i].offset, e->size = r[i].size, e->sum = r[i].sum;
            }
            to->bin_end += size, to->idx_end += good * sizeof *r;
            memset(r, 0, n * sizeof *r);
            if (all(from->idx, r, n * sizeof *r, 0, 1)) from->bin_end = from->idx_end = 0;
        }
    }
    free(data), free(r);
}
static void open_all(const char *path, const char *name) {
    static const char *const folders[] = {"spv", "stage"};
    char at[400];
    size_t bad = 0, loose = 0;
    opened = 1, opened_at = now_us();
    snprintf(dir, sizeof dir, "%.*s", (int)(name - path), path);
    const size_t packed = load(0, "shaders", &bad), added = load(1, "new", &bad);
    merge();
    for (int f = 0; f < 2; f++) {
        snprintf(at, sizeof at, "%s%s", dir, folders[f]);
        DIR *d = opendir(at);
        for (struct dirent *f_; d && (f_ = readdir(d));) {
            struct entry *e;
            if (f_->d_name[0] == '.' || snprintf(at, sizeof at, "%s/%s", folders[f], f_->d_name) >= 32) continue;
            if ((e = find_or_add(at)) && e->where == NOWHERE) e->where = LOOSE, loose++;
        }
        if (d) closedir(d);
    }
    make_room(stores[1].bin, stores[1].bin_end, BIN_ROOM), make_room(stores[1].idx, stores[1].idx_end, IDX_ROOM);
    pthread_t thread;
    running = stores[0].bin >= 0 && stores[0].idx >= 0 && stores[1].bin >= 0 && stores[1].idx >= 0 && !pthread_create(&thread, NULL, writer, NULL);
    if (running) pthread_detach(thread);
    lm3_log("shader cache: %zu pieces in shaders.bin (%llu MB), %zu of them from the last run, %zu more in old files, %zu bad records, read in %lld ms%s",
            packed + added, (unsigned long long)(stores[0].bin_end >> 20), added, loose, bad, (now_us() - opened_at) / 1000, running ? "" : "; IT CANNOT BE WRITTEN");
}

/* ---- reading ---- */
static void *get_locked(const char *path, const char *name, size_t *size) {      /* gives the lock back while it reads a file */
    struct entry *e = find(name);
    char *data = NULL;
    if (!e) return NULL;
    if (e->newest) {
        if ((data = malloc(e->newest->size + 1))) memcpy(data, e->newest->data, *size = e->newest->size);
        return data;
    }
    const int where = e->where, bin = stores[e->store].bin;
    const uint64_t offset = e->offset, sum = e->sum;
    const size_t n = e->size;
    if (where == NOWHERE) return NULL;
    pthread_mutex_unlock(&lock);
    if (where == PACKED) {
        data = malloc(n + 1), *size = n;
        if (data && (!all(bin, data, n, offset, 0) || sum_of(data, n) != sum)) free(data), data = NULL;
    } else {
        struct stat st;
        const int file = open(path, O_RDONLY);
        if (file >= 0 && !fstat(file, &st) && (data = malloc((size_t)st.st_size + 1))) {
            *size = (size_t)st.st_size;
            if (!all(file, data, *size, 0, 0)) free(data), data = NULL;
        }
        if (file >= 0) close(file);
    }
    pthread_mutex_lock(&lock);
    return data;
}
static void add(struct entry *e, const void *a, size_t a_size, const void *b, size_t b_size) {      /* to what is to be written */
    struct piece *p = malloc(sizeof *p + a_size + b_size);
    if (!p) return;
    p->next = NULL, p->entry = e, p->size = a_size + b_size, p->written = 0;
    if (a_size) memcpy(p->data, a, a_size);
    if (b_size) memcpy(p->data + a_size, b, b_size);
    if (e->newest && e->newest->written) kept -= e->newest->size, free(e->newest);
    e->newest = p;
    *last = p, last = &p->next;
    waiting++, bytes += p->size;
    pthread_cond_signal(&more);
}
void *lm3_cache_get(const char *path, size_t *size) {
    const char *name = name_in(path);
    if (!name) return NULL;
    pthread_mutex_lock(&lock);
    if (!opened) open_all(path, name);
    const struct entry *e = find(name);
    const int loose = e && !e->newest && e->where == LOOSE;
    void *data = get_locked(path, name, size);
    if (loose && data && running && e->where == LOOSE && !e->newest) add(find(name), data, *size, NULL, 0);
    pthread_mutex_unlock(&lock);
    return data;
}

/* ---- writing ---- */
static void *writer(void *unused) {
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!first) pthread_cond_wait(&more, &lock);
        for (int ms = 0; ms < EVERY_MS && bytes < BATCH && !atomic_load(&hurry); ms += 100) {
            pthread_mutex_unlock(&lock);
            usleep(100000);
            pthread_mutex_lock(&lock);
        }
        struct piece *batch = first, **end = &first;
        size_t size = 0, n = 0;
        while (*end && (!n || size + (*end)->size <= BATCH)) size += (*end)->size, n++, end = &(*end)->next;
        first = *end, *end = NULL;
        if (!first) last = &first;
        pthread_mutex_unlock(&lock);

        const long long from = now_us();
        const int which = from - opened_at > EARLY_US;
        struct store *s = &stores[which];
        char *data = malloc(size + 1);
        struct record *r = calloc(n, sizeof *r);
        size_t at = 0, i = 0;
        int ok = data && r;
        for (struct piece *p = batch; ok && p; p = p->next, i++) {
            memcpy(data + at, p->data, p->size);
            strcpy(r[i].name, p->entry->name);      /* never changes */
            r[i].offset = s->bin_end + at, r[i].size = (uint32_t)p->size, r[i].magic = MAGIC, r[i].sum = sum_of(p->data, p->size);
            r[i].check = sum_of(&r[i], offsetof(struct record, check));
            at += p->size;
        }
        ok = ok && all(s->bin, data, size, s->bin_end, 1) && all(s->idx, r, n * sizeof *r, s->idx_end, 1);
        const long long took = now_us() - from;
        atomic_fetch_add(&files, (unsigned)n);
        if (!ok) atomic_fetch_add(&failed, (unsigned)n);
        atomic_fetch_add(&write_us, took);
        if (took > atomic_load(&write_longest)) atomic_store(&write_longest, took);
        free(data);

        pthread_mutex_lock(&lock);
        i = 0;
        for (struct piece *p = batch, *next; p; p = next, i++) {
            next = p->next;
            struct entry *e = p->entry;
            if (ok) e->where = PACKED, e->store = which, e->offset = r[i].offset, e->size = r[i].size, e->sum = r[i].sum;
            waiting--, bytes -= p->size;
            if (e->newest == p && which && kept + p->size <= KEPT_MAX) { p->written = 1, kept += p->size; continue; }
            if (e->newest == p) e->newest = NULL;
            free(p);
        }
        if (ok) s->bin_end += size, s->idx_end += n * sizeof *r;
        free(r);
        pthread_cond_broadcast(&room);
    }
    return NULL;
}

void lm3_cache_put(const char *path, int append, const void *data, size_t size) {
    const char *name = name_in(path);
    if (!name) return;
    pthread_mutex_lock(&lock);
    if (!opened) open_all(path, name);
    while (running && bytes && bytes + size > WAITING_MAX) pthread_cond_wait(&room, &lock);
    struct entry *e = running ? find_or_add(name) : NULL;
    size_t before = 0;
    char *old = NULL;
    if (e && append) {      /* what is there and the new, as one new piece */
        do {
            free(old), before = 0;
            struct piece *const seen = e->newest;
            const uint64_t offset = e->offset;
            const int where = e->where;
            old = get_locked(path, name, &before);
            if (seen == e->newest && offset == e->offset && where == e->where) break;
        } while (1);      /* another thread added to it meanwhile */
        if (!old) before = 0;
    }
    if (e) add(e, old, before, data, size);
    pthread_mutex_unlock(&lock);
    free(old);
}

size_t lm3_cache_drain(int milliseconds) {
    atomic_store(&hurry, 1);
    for (;; milliseconds -= 10) {
        size_t left = 1;
        if (!pthread_mutex_trylock(&lock)) {   /* never wait for it: the program may be ending in a crash */
            left = waiting;
            pthread_mutex_unlock(&lock);
        }
        if (!left || milliseconds <= 0) return atomic_store(&hurry, 0), left;
        usleep(10000);
    }
}

void lm3_cost_begin(void) { step_from = now_us(); }
void lm3_cost(int step) {
    const long long now = now_us();
    atomic_fetch_add(&step_us[step], now - step_from);
    step_from = now;
    if (step == LM3_COMPILE) atomic_fetch_add(&shaders, 1);
}

void lm3_cost_report(void) {
    static unsigned shaders_then, files_then;
    const unsigned s = atomic_load(&shaders), f = atomic_load(&files);
    if (s == shaders_then && f == files_then) return;
    shaders_then = s, files_then = f;
    pthread_mutex_lock(&lock);
    const size_t left = waiting;
    pthread_mutex_unlock(&lock);
    const double each = s ? 1000.0 * s : 1000.0;
    lm3_log("new shaders: %u so far, ms each: look %.1f, translate %.1f, compile %.1f; cache pieces: %u written, ms each %.1f, longest %.1f, %u failed, %zu waiting",
            s, (double)atomic_load(&step_us[LM3_LOOK]) / each, (double)atomic_load(&step_us[LM3_TRANSLATE]) / each, (double)atomic_load(&step_us[LM3_COMPILE]) / each,
            f, f ? (double)atomic_load(&write_us) / 1000.0 / f : 0.0, (double)atomic_load(&write_longest) / 1000.0, atomic_load(&failed), left);
}
