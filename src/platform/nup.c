/* The game's data out of a .nup, once, at the first start.

   A .nup is an unencrypted package of the player's own dump (the layout: ps5-kit's nx2/nup.py). Its files are compressed
   with Zstandard, each as one piece of up to 2 GB, and the game reads from the middle of them all the time. So they are
   unpacked into a folder instead of being read in place. Each file's SHA-256 is checked. A file gets its name only when it is
   whole, so a start that was cut short goes on where it stopped. */
#include "nup.h"
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zstd.h>

#define UPDATE_ID 0x0100DCA0064A6800ull         /* version 1.4.0's update: it has the whole game's files */
#define DLC_ID 0x0100DCA0064A7000ull            /* + the pack's number */
enum { UPDATE_VERSION = 327680, ANY = -1, WORKERS = 4, PIECE = 1 << 20, DEPTH = 16 };

typedef struct { char path[512]; uint64_t size, at, stored; uint8_t hash[32], codec; } File;
typedef struct {
    int package;
    uint64_t title;
    int64_t version;
    const char *out;
    uint8_t *toc;
    uint64_t toc_size, dirs, files, kids, strings, strings_size;        /* offsets into toc */
    uint32_t ndirs, nfiles, nkids;
    File *file;
    size_t count, room;
    uint64_t total;
    atomic_size_t next;
    atomic_ullong done;
    atomic_int failed;
    int shown;
    void (*progress)(int);
    pthread_mutex_t lock;
    char *why;
    size_t why_room;
} Job;

static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

/* ---- SHA-256 */
typedef struct { uint32_t h[8]; uint8_t block[64]; uint64_t size; } Sha;
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
static uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }
static void sha_block(Sha *s, const uint8_t *p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = __builtin_bswap32(u32(p + 4 * i));
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + w[i - 7] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, s->h, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
        uint32_t b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof *v);
        v[4] += a, v[0] = a + b;
    }
    for (int i = 0; i < 8; i++) s->h[i] += v[i];
}
static void sha_start(Sha *s) {
    static const uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, h, sizeof h), s->size = 0;
}
static void sha_add(Sha *s, const uint8_t *p, size_t n) {
    while (n) {
        size_t have = s->size % 64, take = 64 - have;
        if (!have && n >= 64) { sha_block(s, p), take = 64; }
        else {
            if (take > n) take = n;
            memcpy(s->block + have, p, take);
            if (have + take == 64) sha_block(s, s->block);
        }
        s->size += take, p += take, n -= take;
    }
}
static int sha_is(Sha *s, const uint8_t hash[32]) {
    const uint64_t bits = __builtin_bswap64(s->size * 8);
    sha_add(s, (const uint8_t *)"\x80", 1);
    while (s->size % 64 != 56) sha_add(s, (const uint8_t *)"", 1);
    sha_add(s, (const uint8_t *)&bits, 8);
    for (int i = 0; i < 8; i++) if (__builtin_bswap32(s->h[i]) != u32(hash + 4 * i)) return 0;
    return 1;
}

/* ---- the package's list of files */
static int fail(Job *j, const char *what, const char *name) {
    pthread_mutex_lock(&j->lock);
    if (!atomic_exchange(&j->failed, 1)) snprintf(j->why, j->why_room, "%s%s%s", what, *name ? ": " : "", name);
    pthread_mutex_unlock(&j->lock);
    return 0;
}
static int read_at(int file, void *to, size_t size, uint64_t at) {
    for (size_t got = 0; got < size;) {
        ssize_t n = pread(file, (char *)to + got, size - got, (off_t)(at + got));
        if (n <= 0) return 0;
        got += (size_t)n;
    }
    return 1;
}
/* 0 for a name that would leave the folder */
static int name_of(const Job *j, const uint8_t *entry, char *to, size_t room) {
    const uint32_t at = u32(entry), n = u32(entry + 4);
    if ((uint64_t)at + n > j->strings_size || !n || n >= room) return 0;
    memcpy(to, j->toc + j->strings + at, n);
    to[n] = 0;
    return strlen(to) == n && !strpbrk(to, "/\\") && strcmp(to, ".") && strcmp(to, "..");
}
static int walk(Job *j, uint32_t dir, const char *prefix, int depth) {
    if (dir >= j->ndirs || depth > DEPTH) return 0;
    const uint8_t *d = j->toc + j->dirs + 24ull * dir;
    const uint32_t first = u32(d + 8), n = u32(d + 12);
    if ((uint64_t)first + n > j->nkids) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t kid = u32(j->toc + j->kids + 4ull * (first + i));
        char name[256], path[512];
        const int is_dir = kid < j->ndirs;
        if (!is_dir && kid - j->ndirs >= j->nfiles) return 0;
        const uint8_t *e = is_dir ? j->toc + j->dirs + 24ull * kid : j->toc + j->files + 80ull * (kid - j->ndirs);
        if (!name_of(j, e, name, sizeof name) || snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "/" : "", name) >= (int)sizeof path) return 0;
        if (is_dir) {
            if (!walk(j, kid, path, depth + 1)) return 0;
            continue;
        }
        if (j->count == j->room) {
            File *more = realloc(j->file, (j->room = j->room * 2 + 256) * sizeof *more);
            if (!more) return 0;
            j->file = more;
        }
        File *f = &j->file[j->count++];
        memcpy(f->path, path, sizeof path);
        f->size = u64(e + 8), f->at = u64(e + 16), f->stored = u64(e + 24), f->codec = e[64];
        memcpy(f->hash, e + 32, 32);
        j->total += f->size;
    }
    return 1;
}
enum { FAILED, LISTED, OTHER };
/* OTHER: the package is good and has not this title */
static int read_list(Job *j, const char *path) {
    uint8_t head[0xb0];
    struct stat st;
    if (!read_at(j->package, head, sizeof head, 0) || memcmp(head, "NUP\1", 4) || memcmp(head + 0x80, "TOC\1", 4)) return fail(j, "This is not a .nup", path);
    if (fstat(j->package, &st) || (uint64_t)st.st_size < u64(head + 0x40)) return fail(j, "The .nup is not complete, copy it again", path);
    const uint64_t titles = u32(head + 0x84), dirs = u64(head + 0x88), files = u64(head + 0x90), strings = u64(head + 0x98);
    j->strings_size = u64(head + 0xa0);
    if (titles > 4096 || dirs > 1 << 20 || files > 1 << 20 || strings > 256u << 20 || j->strings_size > 256u << 20) return fail(j, "The .nup's list cannot be read", path);
    /* offsets in the format are from 0x80; so are ours */
    j->dirs = 0x30 + 0x40 * titles, j->files = j->dirs + 24 * dirs, j->kids = j->files + 80 * files, j->strings = strings;
    j->ndirs = (uint32_t)dirs, j->nfiles = (uint32_t)files, j->toc_size = strings + j->strings_size;
    if (j->kids > strings) return fail(j, "The .nup's list cannot be read", path);
    j->nkids = (uint32_t)((strings - j->kids) / 4);
    if (!(j->toc = malloc(j->toc_size)) || !read_at(j->package, j->toc, j->toc_size, 0x80)) return fail(j, "The .nup's list cannot be read", path);
    for (uint64_t i = 0; i < titles; i++) {
        const uint8_t *t = j->toc + 0x30 + 0x40 * i;
        if (u64(t) != j->title || (j->version != ANY && u32(t + 20) != j->version) || u32(t + 16) == 0xffffffff) continue;
        return walk(j, u32(t + 16), "", 0) && j->count ? LISTED : fail(j, "The .nup's list cannot be read", path);
    }
    return OTHER;
}

/* ---- unpacking */
static int there(const Job *j, const File *f, char *path, size_t room) {
    struct stat st;
    snprintf(path, room, "%s/%s", j->out, f->path);
    return !stat(path, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size == f->size;
}
static void add_done(Job *j, uint64_t n) {
    const int percent = (int)((atomic_fetch_add(&j->done, n) + n) * 100 / (j->total ? j->total : 1));
    pthread_mutex_lock(&j->lock);
    if (percent > j->shown) { j->shown = percent; if (j->progress) j->progress(percent); }
    pthread_mutex_unlock(&j->lock);
}
static int put(int out, Sha *sha, const uint8_t *p, size_t n) {
    sha_add(sha, p, n);
    while (n) {
        ssize_t w = write(out, p, n);
        if (w <= 0) return 0;
        p += w, n -= (size_t)w;
    }
    return 1;
}
static int unpack(Job *j, const File *f, uint8_t *in, uint8_t *out_buffer, ZSTD_DCtx *z) {
    char path[1024], part[1040];
    if (there(j, f, path, sizeof path)) { add_done(j, f->size); return 1; }
    if (f->codec > 1) return fail(j, "The .nup stores a file in a way this program does not know", f->path);
    for (char *s = path + strlen(j->out) + 1; (s = strchr(s, '/')); *s++ = '/') { *s = 0; mkdir(path, 0777); }
    snprintf(part, sizeof part, "%s.part", path);
    int out = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) return fail(j, "A file cannot be written", path);
    Sha sha;
    sha_start(&sha);
    ZSTD_DCtx_reset(z, ZSTD_reset_session_only);
    const char *bad = NULL;
    size_t rest = 0;                        /* zstd: 0 when a frame has ended */
    for (uint64_t at = 0; at < f->stored && !bad && !atomic_load(&j->failed);) {
        const size_t n = f->stored - at < PIECE ? (size_t)(f->stored - at) : PIECE;
        if (!read_at(j->package, in, n, f->at + at)) { bad = "The .nup cannot be read"; break; }
        at += n;
        if (!f->codec) {
            if (!put(out, &sha, in, n)) bad = "A file cannot be written (is the disk full?)";
            else add_done(j, n);
            continue;
        }
        ZSTD_inBuffer from = {in, n, 0};
        ZSTD_outBuffer to;
        do {
            to = (ZSTD_outBuffer){out_buffer, PIECE, 0};
            rest = ZSTD_decompressStream(z, &to, &from);
            if (ZSTD_isError(rest) || sha.size + to.pos > f->size) bad = "The .nup is damaged, copy it again";
            else if (!put(out, &sha, out_buffer, to.pos)) bad = "A file cannot be written (is the disk full?)";
            else add_done(j, to.pos);
        } while (!bad && (from.pos < from.size || (rest && to.pos == to.size)));
    }
    if (close(out) && !bad) bad = "A file cannot be written (is the disk full?)";
    if (!bad && !atomic_load(&j->failed) && (rest || sha.size != f->size || !sha_is(&sha, f->hash))) bad = "The .nup is damaged, copy it again";
    if (!bad && !atomic_load(&j->failed) && rename(part, path)) bad = "A file cannot be renamed";
    if (bad || atomic_load(&j->failed)) { unlink(part); return bad ? fail(j, bad, f->path) : 0; }
    return 1;
}
static void *worker(void *arg) {
    Job *j = arg;
    uint8_t *in = malloc(PIECE), *out = malloc(PIECE);
    ZSTD_DCtx *z = ZSTD_createDCtx();
    if (!in || !out || !z) fail(j, "There is not enough memory to unpack the .nup", "");
    for (size_t i; !atomic_load(&j->failed) && (i = atomic_fetch_add(&j->next, 1)) < j->count;) unpack(j, &j->file[i], in, out, z);
    ZSTD_freeDCtx(z);
    free(in), free(out);
    return NULL;
}
static int largest_first(const void *a, const void *b) {
    const uint64_t x = ((const File *)a)->size, y = ((const File *)b)->size;
    return (x < y) - (x > y);
}

/* the package in the folder that has the title, open and with its list read. What is wrong with another one is said only
   when none has it. */
static int find(Job *j, const char *folder) {
    DIR *d = opendir(folder);
    int seen = 0, listed = 0;
    for (struct dirent *e; d && !listed && (e = readdir(d));) {
        char path[1024];
        const size_t n = strlen(e->d_name);
        if (n <= 4 || strcasecmp(e->d_name + n - 4, ".nup") || e->d_name[0] == '.' ||         /* ._x.nup: made by macOS */
            snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= (int)sizeof path) continue;
        seen = 1;
        if ((j->package = open(path, O_RDONLY)) < 0) { fail(j, "The .nup cannot be opened", path); continue; }
        if ((listed = read_list(j, path) == LISTED)) break;
        close(j->package), free(j->toc), free(j->file);
        j->package = -1, j->toc = NULL, j->file = NULL, j->count = j->room = 0, j->total = 0;
    }
    if (d) closedir(d);
    if (listed) atomic_store(&j->failed, 0), j->why[0] = 0;
    return listed ? LISTED : atomic_load(&j->failed) ? FAILED : seen ? OTHER : -1;
}

static const char *data_of(uint64_t title, int64_t version, const char *ready, const char *folder, const char *out, void (*progress)(int), char *why, size_t room) {
    char mark[1024], path[1024];
    struct stat st;
    why[0] = 0;
    if (!stat(ready, &st) && S_ISDIR(st.st_mode)) return ready;
    snprintf(mark, sizeof mark, "%s.complete", out);
    if (!stat(mark, &st) && !stat(out, &st)) return out;

    Job j = {.package = -1, .title = title, .version = version, .out = out, .progress = progress, .lock = PTHREAD_MUTEX_INITIALIZER, .why = why, .why_room = room};
    const int found = find(&j, folder);
    if (found != LISTED) {
        if (title != UPDATE_ID) return NULL;        /* a pack nobody has is nothing to report, `why` is empty then */
        if (found == OTHER) snprintf(why, room, "The .nup has no version 1.4.0 of the game: %s", folder);
        else if (found != FAILED) snprintf(why, room, "The game's data was not found: copy your .nup to %s", folder);
        return NULL;
    }
    uint64_t missing = 0;
    struct statvfs disk;
    for (size_t i = 0; i < j.count; i++) if (!there(&j, &j.file[i], path, sizeof path)) missing += j.file[i].size;
    mkdir(out, 0777);
    if (!statvfs(out, &disk) && (uint64_t)disk.f_bavail * disk.f_frsize < missing + (64u << 20)) {
        snprintf(path, sizeof path, "%llu MB", (unsigned long long)(missing >> 20));
        fail(&j, "There is not enough free space to unpack the game's data", path);
    } else {
        pthread_t thread[WORKERS];
        int n = 0;
        qsort(j.file, j.count, sizeof *j.file, largest_first);
        while (n < WORKERS && !pthread_create(&thread[n], NULL, worker, &j)) n++;
        if (!n) worker(&j);
        while (n) pthread_join(thread[--n], NULL);
    }
    if (!atomic_load(&j.failed)) {
        int f = open(mark, O_WRONLY | O_CREAT, 0666);
        if (f >= 0) close(f);
    }
    close(j.package);
    free(j.toc), free(j.file);
    return atomic_load(&j.failed) ? NULL : out;
}

const char *lm3_nup_romfs(const char *ready, const char *folder, const char *out, void (*progress)(int), char *why, size_t room) {
    return data_of(UPDATE_ID, UPDATE_VERSION, ready, folder, out, progress, why, room);
}
const char *lm3_nup_dlc(int pack, const char *ready, const char *folder, const char *out, void (*progress)(int), char *why, size_t room) {
    return data_of(DLC_ID + (uint64_t)pack, ANY, ready, folder, out, progress, why, room);
}
