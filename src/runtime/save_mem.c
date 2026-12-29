#include "save_mem.h"
#include "log.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FILES 256
#define SIZE_MAX_ ((size_t)64 << 20)      /* of one file */
#define MAGIC 0x31564153334d4cull         /* "LM3SAV1" */

/* What a name holds. `data` is never changed once a second list has it (refs > 1): a write takes a copy first. */
struct blob { int refs, folder; size_t size, room; char *data; };
struct list { int n; struct { char name[200]; struct blob *blob; } at[FILES]; };
struct lm3_save_file { struct lm3_save_file *next; char name[200]; int mode; };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER;
static struct list now, committed, on_disk;      /* the game's; its last commit; what the folder has */
static struct lm3_save_file *open_files;
static char root[300];
static int loaded, running;
static unsigned commits, safe;                   /* number of the last commit, and of the last one that is on the disk */

/* ---- lists; with the lock held ---- */
static void drop(struct blob *b) { if (b && !--b->refs) free(b->data), free(b); }
static struct blob *blob_new(const void *data, size_t size, int folder) {
    struct blob *b = calloc(1, sizeof *b);
    if (!b || !(b->data = calloc(1, size + 1))) { free(b); return NULL; }
    if (data) memcpy(b->data, data, size);
    b->refs = 1, b->folder = folder, b->size = b->room = size;
    return b;
}
static int find(const struct list *l, const char *name) {
    for (int i = 0; i < l->n; i++) if (!strcasecmp(l->at[i].name, name)) return i;
    return -1;
}
static void clear(struct list *l) { while (l->n) drop(l->at[--l->n].blob); }
static void copy(struct list *to, const struct list *from) {
    for (int i = 0; i < from->n; i++) from->at[i].blob->refs++;
    clear(to);
    *to = *from;
}
static int put(struct list *l, const char *name, struct blob *b) {      /* takes the blob */
    int i = find(l, name);
    if (!b || (i < 0 && l->n == FILES)) { drop(b); return 0; }
    if (i < 0) snprintf(l->at[i = l->n++].name, sizeof l->at->name, "%s", name);
    else drop(l->at[i].blob);
    l->at[i].blob = b;
    return 1;
}
static void take(struct list *l, int i) { drop(l->at[i].blob); l->at[i] = l->at[--l->n]; }
static int clean(char to[200], const char *name) {      /* '/' between folders, none at the ends */
    while (*name == '/' || *name == '\\') name++;
    size_t n = strlen(name);
    while (n && (name[n - 1] == '/' || name[n - 1] == '\\')) n--;
    if (n >= 200) return 0;
    for (size_t i = 0; i < n; i++) to[i] = name[i] == '\\' ? '/' : name[i];
    to[n] = 0;
    return 1;
}

/* ---- the disk ---- */
static uint64_t sum_of(const char *p, size_t size) {
    uint64_t h = 0xcbf29ce484222325ull ^ size;
    while (size--) h = (h ^ (unsigned char)*p++) * 0x100000001b3ull;
    return h;
}
static int write_whole(const char *path, const char *data, size_t size, int sync) {
    const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (f < 0) return 0;
    int ok = 1;
    while (ok && size) {
        const ssize_t n = write(f, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) ok = 0; else data += n, size -= (size_t)n;
    }
    if (ok && sync && fsync(f)) ok = 0;
    if (close(f)) ok = 0;
    return ok;
}
static char *read_whole(const char *path, size_t *size) {      /* NULL also when it cannot be read to its end */
    struct stat st;
    const int f = open(path, O_RDONLY);
    char *data = NULL;
    if (f < 0) return NULL;
    if (!fstat(f, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= SIZE_MAX_ * 2 && (data = malloc((size_t)st.st_size + 1))) {
        size_t at = 0;
        *size = (size_t)st.st_size;
        while (at < *size) {
            const ssize_t n = read(f, data + at, *size - at);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { free(data), data = NULL; break; }
            at += (size_t)n;
        }
    }
    close(f);
    return data;
}

/* <root>.pending: the head, then for each change its record and the file's data. A change without a kind is a deletion. */
struct head { uint64_t magic, size, sum; };      /* of all after the head */
struct change { char name[200]; uint64_t size; uint32_t kind, unused; };

static int place(const struct change *c, const char *data) {      /* one change into the folder; can be done again */
    char path[600], tmp[320];
    snprintf(path, sizeof path, "%s/%s", root, c->name);
    if (c->kind == LM3_SAVE_NONE) return !unlink(path) || errno == ENOENT || !rmdir(path) || errno == ENOENT;
    if (c->kind == LM3_SAVE_FOLDER) return !mkdir(path, 0777) || errno == EEXIST;
    snprintf(tmp, sizeof tmp, "%s.placing", root);
    return write_whole(tmp, data, (size_t)c->size, 1) && !rename(tmp, path);
}
static int place_all(const char *data, size_t size) {      /* folders come before what is in them: the order of the changes */
    int ok = 1;
    for (size_t at = 0; at + sizeof(struct change) <= size;) {
        struct change c;
        memcpy(&c, data + at, sizeof c), at += sizeof c;
        ok &= place(&c, data + at);
        at += (size_t)c.size;
    }
    return ok;
}
static int pending_ok(const char *data, size_t size) {
    struct head h;
    if (size < sizeof h) return 0;
    memcpy(&h, data, sizeof h);
    if (h.magic != MAGIC || h.size != size - sizeof h || h.sum != sum_of(data + sizeof h, size - sizeof h)) return 0;
    for (size_t at = sizeof h; at < size;) {
        struct change c;
        if (size - at < sizeof c) return 0;
        memcpy(&c, data + at, sizeof c), at += sizeof c;
        if (!memchr(c.name, 0, sizeof c.name) || !c.name[0] || strstr(c.name, "../") || c.kind > LM3_SAVE_FOLDER || c.size > size - at) return 0;
        at += (size_t)c.size;
    }
    return 1;
}
static int recover(void) {
    char path[320];
    size_t size;
    snprintf(path, sizeof path, "%s.pending", root);
    if (access(path, F_OK)) return 1;
    char *data = read_whole(path, &size);
    int ok = 1;
    if (data && pending_ok(data, size)) {
        ok = place_all(data + sizeof(struct head), size - sizeof(struct head));
        lm3_log("save: the last commit was not in place yet, it is %s", ok ? "now" : "STILL NOT: the disk refuses");
    } else if (data) lm3_log("save: %s is not whole and is left out", path);
    else ok = 0;
    free(data);
    if (ok) unlink(path);
    return ok;
}
static int load(const char *folder, struct list *l) {
    char path[600];
    snprintf(path, sizeof path, "%s%s%s", root, *folder ? "/" : "", folder);
    DIR *d = opendir(path);
    int ok = d != NULL;
    for (struct dirent *e; ok && (e = readdir(d));) {
        char name[200];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if ((size_t)snprintf(name, sizeof name, "%s%s%s", folder, *folder ? "/" : "", e->d_name) >= sizeof name) { ok = 0; break; }
        snprintf(path, sizeof path, "%s/%s", root, name);
        if (stat(path, &st)) ok = 0;
        else if (S_ISDIR(st.st_mode)) ok = put(l, name, blob_new(NULL, 0, 1)) && load(name, l);
        else {
            size_t size;
            char *data = read_whole(path, &size);
            ok = data && put(l, name, blob_new(data, size, 0));
            free(data);
        }
    }
    if (d) closedir(d);
    return ok;
}

/* The changes from what the folder has to a commit, as <root>.pending has them. Deletions first, folders before files. */
static char *changes(const struct list *from, const struct list *to, size_t *size) {
    size_t total = sizeof(struct head);
    for (int i = 0; i < from->n; i++) total += sizeof(struct change);
    for (int i = 0; i < to->n; i++) total += sizeof(struct change) + to->at[i].blob->size;
    char *data = malloc(total), *p = data;
    if (!data) return NULL;
    p += sizeof(struct head);
    for (int part = 0; part < 3; part++) {
        const struct list *l = part ? to : from, *other = part ? from : to;
        /* by the length of the name, so a folder is made before what is in it, and goes after it */
        for (int step = 1; step < 200; step++) for (int i = 0; i < l->n; i++) {
            if ((int)strlen(l->at[i].name) != (part ? step : 200 - step)) continue;
            const int j = find(other, l->at[i].name);
            const struct blob *b = l->at[i].blob, *o = j < 0 ? NULL : other->at[j].blob;
            const int same = o && o->folder == b->folder && (part == 0 || (o->size == b->size && !memcmp(o->data, b->data, b->size)));
            if (same || (part && b->folder != (part == 1))) continue;
            struct change c = {.size = part ? b->size : 0, .kind = !part ? LM3_SAVE_NONE : b->folder ? LM3_SAVE_FOLDER : LM3_SAVE_FILE};
            strcpy(c.name, l->at[i].name);
            memcpy(p, &c, sizeof c), p += sizeof c;
            if (part) memcpy(p, b->data, b->size), p += b->size;
        }
    }
    *size = (size_t)(p - data);
    const struct head h = {MAGIC, *size - sizeof h, sum_of(data + sizeof h, *size - sizeof h)};
    memcpy(data, &h, sizeof h);
    return data;
}
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

static void *writer(void *unused) {
    (void)unused;
    static struct list target;      /* only this thread's; its blobs are never written to */
    pthread_mutex_lock(&lock);
    for (;;) {
        while (safe == commits) pthread_cond_wait(&more, &lock);
        const unsigned number = commits;      /* commits that came in between are in the last one */
        copy(&target, &committed);
        pthread_mutex_unlock(&lock);

        char path[320], tmp[330];
        size_t size = 0;
        const long long from = now_ms();
        snprintf(path, sizeof path, "%s.pending", root), snprintf(tmp, sizeof tmp, "%s.tmp", path);
        char *data = changes(&on_disk, &target, &size);      /* on_disk is this thread's after the mount */
        const int nothing = data && size == sizeof(struct head);
        const int ok = data && (nothing || (write_whole(tmp, data, size, 1) && !rename(tmp, path)));
        const long long safe_at = now_ms();
        if (ok) {
            pthread_mutex_lock(&lock);
            safe = number;
            pthread_mutex_unlock(&lock);
            while (!nothing && !place_all(data + sizeof(struct head), size - sizeof(struct head))) {
                lm3_log("save: a file of commit %u cannot get its place (%s), tried again", number, strerror(errno));
                sleep(5);
            }
            if (!nothing) unlink(path);
            pthread_mutex_lock(&lock);
            copy(&on_disk, &target);
            pthread_mutex_unlock(&lock);
        }
        lm3_log("save: commit %u, %zu KB, safe after %lld ms, in place after %lld ms%s", number, size >> 10, safe_at - from, now_ms() - from,
                ok ? "" : "; THE DISK REFUSED, tried again");
        free(data);
        if (!ok) sleep(5);
        pthread_mutex_lock(&lock);
        clear(&target);
    }
    return NULL;
}

/* ---- the game's side ---- */
int lm3_save_mount(const char *path) {
    pthread_mutex_lock(&lock);
    if (!loaded) {
        pthread_t thread;
        snprintf(root, sizeof root, "%s", path);
        for (char *p = root; *p; p++) if (*p == '\\') *p = '/';
        const int ok = recover() && load("", &on_disk);
        if (ok && !running) {
            running = !pthread_create(&thread, NULL, writer, NULL);
            if (running) pthread_detach(thread);
        }
        loaded = ok && running;
        if (loaded) copy(&committed, &on_disk);
        else clear(&on_disk);
        lm3_log("save: %d files in memory%s", on_disk.n, loaded ? "" : ": NOT, the folder cannot be read");
    }
    if (loaded) copy(&now, &committed);
    const int ok = loaded;
    pthread_mutex_unlock(&lock);
    return ok;
}
void lm3_save_unmount(void) {
    pthread_mutex_lock(&lock);
    for (struct lm3_save_file *f; (f = open_files);) open_files = f->next, free(f);
    copy(&now, &committed);
    pthread_mutex_unlock(&lock);
}
int lm3_save_commit(void) {
    int refused = 0;
    pthread_mutex_lock(&lock);
    for (const struct lm3_save_file *f = open_files; f; f = f->next) refused |= (f->mode & 2) != 0;
    if (!refused) {
        copy(&committed, &now);
        commits++;
        pthread_cond_signal(&more);
    }
    pthread_mutex_unlock(&lock);
    return refused;
}
int lm3_save_drain(int milliseconds) {
    for (;; milliseconds -= 10) {
        int left = 1;
        if (!pthread_mutex_trylock(&lock)) {      /* never wait for it: the program may be ending in a crash */
            left = safe != commits;
            pthread_mutex_unlock(&lock);
        }
        if (!left || milliseconds <= 0) return left;
        usleep(10000);
    }
}

unsigned lm3_save_number(void) {
    pthread_mutex_lock(&lock);
    const unsigned n = loaded ? commits + 1 : 0;
    pthread_mutex_unlock(&lock);
    return n;
}
size_t lm3_save_committed(const char *name, void *to, size_t room) {
    pthread_mutex_lock(&lock);
    const int i = find(&committed, name);
    const struct blob *b = i < 0 ? NULL : committed.at[i].blob;
    const size_t size = b && !b->folder && b->size <= room ? b->size : 0;
    if (size) memcpy(to, b->data, size);
    pthread_mutex_unlock(&lock);
    return size;
}

int lm3_save_type(const char *name) {
    char n[200];
    if (!clean(n, name)) return LM3_SAVE_NONE;
    if (!*n) return LM3_SAVE_FOLDER;
    pthread_mutex_lock(&lock);
    const int i = find(&now, n), type = i < 0 ? LM3_SAVE_NONE : now.at[i].blob->folder ? LM3_SAVE_FOLDER : LM3_SAVE_FILE;
    pthread_mutex_unlock(&lock);
    return type;
}
int lm3_save_create(const char *name, size_t size, int folder) {
    char n[200];
    if (!clean(n, name) || !*n || size > SIZE_MAX_) return 0;
    pthread_mutex_lock(&lock);
    const int ok = find(&now, n) < 0 && put(&now, n, blob_new(NULL, folder ? 0 : size, folder));
    pthread_mutex_unlock(&lock);
    return ok;
}
int lm3_save_delete(const char *name) {
    char n[200];
    if (!clean(n, name) || !*n) return 0;
    const size_t len = strlen(n);
    pthread_mutex_lock(&lock);
    int i = find(&now, n);
    for (int k = 0; i >= 0 && k < now.n; k++) if (!strncasecmp(now.at[k].name, n, len) && now.at[k].name[len] == '/') i = -1;
    if (i >= 0) take(&now, i);
    pthread_mutex_unlock(&lock);
    return i >= 0;
}
int lm3_save_rename(const char *from, const char *to) {
    char a[200], b[200];
    if (!clean(a, from) || !clean(b, to) || !*b) return 0;
    pthread_mutex_lock(&lock);
    const int i = find(&now, a), ok = i >= 0 && !now.at[i].blob->folder && find(&now, b) < 0;
    if (ok) strcpy(now.at[i].name, b);
    pthread_mutex_unlock(&lock);
    return ok;
}
int lm3_save_list(const char *folder, int i, char name[256], size_t *size) {
    char n[200];
    int type = LM3_SAVE_NONE;
    if (!clean(n, folder)) return type;
    const size_t len = *n ? strlen(n) + 1 : 0;
    pthread_mutex_lock(&lock);
    for (int k = 0; k < now.n; k++) {
        const char *full = now.at[k].name;
        if (len && (strncasecmp(full, n, len - 1) || full[len - 1] != '/')) continue;
        if (strchr(full + len, '/') || i--) continue;
        snprintf(name, 256, "%s", full + len);
        *size = now.at[k].blob->size;
        type = now.at[k].blob->folder ? LM3_SAVE_FOLDER : LM3_SAVE_FILE;
        break;
    }
    pthread_mutex_unlock(&lock);
    return type;
}

struct lm3_save_file *lm3_save_open(const char *name, int mode) {
    struct lm3_save_file *f = calloc(1, sizeof *f);
    if (!f || !clean(f->name, name)) { free(f); return NULL; }
    pthread_mutex_lock(&lock);
    const int i = find(&now, f->name);
    if (i < 0 || now.at[i].blob->folder) free(f), f = NULL;
    else f->mode = mode, f->next = open_files, open_files = f;
    pthread_mutex_unlock(&lock);
    return f;
}
int lm3_save_is(const void *file, int *mode) {
    pthread_mutex_lock(&lock);
    const struct lm3_save_file *f = open_files;
    while (f && f != file) f = f->next;
    if (f && mode) *mode = f->mode;
    pthread_mutex_unlock(&lock);
    return f != NULL;
}
void lm3_save_close(struct lm3_save_file *file) {
    pthread_mutex_lock(&lock);
    struct lm3_save_file **f = &open_files;
    while (*f && *f != file) f = &(*f)->next;
    if (*f) *f = file->next, free(file);
    pthread_mutex_unlock(&lock);
}
static struct blob *blob_of(const struct lm3_save_file *f) { const int i = find(&now, f->name); return i < 0 ? NULL : now.at[i].blob; }
static struct blob *own(const struct lm3_save_file *f, size_t size) {      /* the file's data, only the game's, with room for this */
    const int i = find(&now, f->name);
    if (i < 0 || size > SIZE_MAX_) return NULL;
    struct blob *b = now.at[i].blob;
    if (b->refs > 1 || size > b->room) {
        struct blob *mine = blob_new(NULL, size > b->size ? size : b->size, 0);
        if (!mine) return NULL;
        memcpy(mine->data, b->data, b->size);
        mine->size = b->size;
        drop(b);
        now.at[i].blob = b = mine;
    }
    return b;
}
size_t lm3_save_read(struct lm3_save_file *f, uint64_t at, void *to, size_t size) {
    pthread_mutex_lock(&lock);
    const struct blob *b = blob_of(f);
    if (!b || at >= b->size) size = 0;
    else if (size > b->size - at) size = b->size - (size_t)at;
    if (size) memcpy(to, b->data + at, size);
    pthread_mutex_unlock(&lock);
    return size;
}
int lm3_save_write(struct lm3_save_file *f, uint64_t at, const void *from, size_t size) {
    if (at > SIZE_MAX_ || size > SIZE_MAX_) return 0;
    const size_t end = (size_t)at + size;
    pthread_mutex_lock(&lock);
    struct blob *b = own(f, end);
    if (b) {
        if (at > b->size) memset(b->data + b->size, 0, (size_t)at - b->size);
        if (size) memcpy(b->data + at, from, size);
        if (end > b->size) b->size = end;
    }
    pthread_mutex_unlock(&lock);
    return b != NULL;
}
int lm3_save_resize(struct lm3_save_file *f, size_t size) {
    pthread_mutex_lock(&lock);
    struct blob *b = own(f, size);
    if (b) {
        if (size > b->size) memset(b->data + b->size, 0, size - b->size);
        b->size = size;
    }
    pthread_mutex_unlock(&lock);
    return b != NULL;
}
size_t lm3_save_size(struct lm3_save_file *f) {
    pthread_mutex_lock(&lock);
    const struct blob *b = blob_of(f);
    const size_t size = b ? b->size : 0;
    pthread_mutex_unlock(&lock);
    return size;
}
