/* memory.c on a Mac: its pages are 16 KB as the console's are. The kernel's calls are played by mmap, and physical memory by
   one shared file, so that memory really moves, stays or goes with its physical address. */
#include "check.h"
#include "memory.h"
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define UNIT 0x10000
enum { UNITS = 4096 };                       /* 256 MB of physical memory */
static int file = -1;
static unsigned char used[UNITS];
static pthread_mutex_t kernel = PTHREAD_MUTEX_INITIALIZER;
static int largest = UNITS;                  /* no free piece is larger */

static int in_use(void) { int n = 0; for (int i = 0; i < UNITS; i++) n += used[i]; return n; }
int64_t sceKernelGetDirectMemorySize(void) { return (int64_t)UNITS * UNIT; }
int32_t sceKernelAllocateDirectMemory(int64_t from, int64_t to, size_t size, size_t align, int type, int64_t *start) {
    (void)from, (void)to, (void)align, (void)type;
    const int n = (int)(size / UNIT);
    int bad = -1;
    pthread_mutex_lock(&kernel);
    for (int i = 0, run = 0; n <= largest && i < UNITS && bad; i++) {
        run = used[i] ? 0 : run + 1;
        if (run == n) memset(used + i + 1 - n, 1, (size_t)n), *start = (int64_t)(i + 1 - n) * UNIT, bad = 0;
    }
    pthread_mutex_unlock(&kernel);
    return bad;
}
int32_t sceKernelReleaseDirectMemory(int64_t start, size_t size) {
    pthread_mutex_lock(&kernel);
    for (size_t i = 0; i < size / UNIT; i++) CHECK(used[(size_t)start / UNIT + i]), used[(size_t)start / UNIT + i] = 0;
    pthread_mutex_unlock(&kernel);
    return 0;
}
int32_t sceKernelMapDirectMemory(void **at, size_t size, int protection, int flags, int64_t start, size_t align) {
    (void)align;
    void *p = mmap(*at, size, protection, MAP_SHARED | (flags & 0x10 ? MAP_FIXED : 0), file, start);
    if (p == MAP_FAILED) return -1;
    *at = p;
    return 0;
}
int32_t sceKernelReserveVirtualRange(void **at, size_t size, int flags, size_t align) {
    const int fixed = flags & 0x10;
    char *p = mmap(*at, fixed ? size : size + align, PROT_NONE, MAP_PRIVATE | MAP_ANON | (fixed ? MAP_FIXED : 0), -1, 0);
    if (p == MAP_FAILED) return -1;
    char *start = (char *)(((uintptr_t)p + align - 1) & ~(uintptr_t)(align - 1));
    if (!fixed) {
        if (start > p) munmap(p, (size_t)(start - p));
        munmap(start + size, align - (size_t)(start - p));
    }
    *at = start;
    return 0;
}
int32_t sceKernelMunmap(void *at, size_t size) { return munmap(at, size); }
int32_t sceKernelMprotect(const void *at, size_t size, int protection) { return mprotect((void *)(uintptr_t)at, size, protection); }
int32_t sceKernelQueryMemoryProtection(void *at, void **start, void **end, uint32_t *protection) {
    *start = at, *end = (char *)at + 0x4000, *protection = LM3_RW;
    return 0;
}

static volatile int crashes;
static uintptr_t open_at;
static void crash(int sig, siginfo_t *info, void *context) {     /* the handler that was there before ours */
    (void)sig, (void)context;
    crashes++;
    open_at = (uintptr_t)info->si_addr & ~(uintptr_t)0x3fff;
    mmap((void *)open_at, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
}

static __attribute__((noinline)) int deep(int n) {               /* 4 KB of stack a call */
    volatile char here[4096];
    here[0] = (char)n;
    return n ? deep(n - 1) + (here[0] == (char)n) : 0;
}
static int depth_reached;
static void *use_stack(void *unused) {
    (void)unused;
    depth_reached = deep(10000);
    volatile char wide[1 << 20];                                 /* jumps over many units at once */
    wide[0] = 1;
    depth_reached += wide[0];
    return NULL;
}

int main(int argc, char **argv) {
    char name[512];
    snprintf(name, sizeof name, "%s/physical", argc > 1 ? argv[1] : "/tmp");
    CHECK((file = open(name, O_RDWR | O_CREAT | O_TRUNC, 0600)) >= 0);
    unlink(name);
    CHECK(!ftruncate(file, (off_t)UNITS * UNIT));
    memset(mmap(NULL, 64 * UNIT, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0), 0xaa, 64 * UNIT);   /* what a last user left */

    struct sigaction first = {.sa_sigaction = crash, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    sigaction(SIGSEGV, &first, NULL);
    sigaction(SIGBUS, &first, NULL);
    lm3_mem_signal_stack();
    lm3_mem_catch();
    lm3_mem_catch();                                             /* twice is no loop */

    /* a plain range: aligned, zeroed, in pieces when it has to be */
    largest = 3;
    unsigned char *a = lm3_mem_map(0, 10 * UNIT + 5, LM3_BACKED);
    largest = UNITS;
    CHECK(a && !((uintptr_t)a % UNIT) && in_use() == 11);
    int sum = 0;
    for (int i = 0; i < 11 * UNIT; i++) sum |= a[i];
    CHECK(sum == 0);
    CHECK(!lm3_mem_is_watched((uintptr_t)a, 1) && !lm3_mem_written((uintptr_t)a, 1, 1, NULL, 0, NULL));

    /* protection: access is taken only from whole pages */
    CHECK(!lm3_mem_protect((uintptr_t)a, 0x5000, LM3_READ));
    a[0x4000] = 1;
    CHECK(crashes == 0);
    a[0x3000] = 1;
    CHECK(crashes == 1 && open_at == (uintptr_t)a);              /* not ours: passed on */
    CHECK(!lm3_mem_unmap(a) && in_use() == 0);
    CHECK(lm3_mem_unmap(a) == -1);

    /* at an address, and only there */
    unsigned char *anywhere = lm3_mem_map(0, 64 * UNIT, 0);
    const uintptr_t fixed = (uintptr_t)anywhere;                 /* somewhere that is free on this Mac */
    CHECK(anywhere && !lm3_mem_unmap(anywhere));
    unsigned char *f = lm3_mem_map(fixed, 3 * UNIT, 0);
    CHECK((uintptr_t)f == fixed && in_use() == 0);
    CHECK(!lm3_mem_map(fixed + UNIT, UNIT, LM3_BACKED) && in_use() == 0);
    CHECK(!lm3_mem_map(fixed + 1, UNIT, 0));
    uintptr_t lo, hi;
    int bits;
    CHECK(lm3_mem_query(fixed + 5, &lo, &hi, &bits) == 1 && lo == fixed && hi == fixed + 3 * UNIT);
    /* memory in the middle; committed again it keeps what is in it; dropped it is zero */
    CHECK(!lm3_mem_commit(fixed + UNIT, UNIT, LM3_RW) && in_use() == 1);
    f[UNIT] = 7, f[2 * UNIT - 1] = 8;
    CHECK(!lm3_mem_commit(fixed + UNIT, UNIT, LM3_RW) && f[UNIT] == 7);
    CHECK(lm3_mem_query(fixed + UNIT, &lo, &hi, &bits) == 2 && lo == fixed + UNIT && bits == LM3_RW);
    CHECK(!lm3_mem_drop(fixed + UNIT, 0x1000) && f[UNIT] == 0 && f[2 * UNIT - 1] == 8 && in_use() == 1);
    CHECK(!lm3_mem_drop(fixed, 3 * UNIT) && in_use() == 0);
    CHECK(!lm3_mem_commit(fixed + UNIT, UNIT, LM3_RW) && f[2 * UNIT - 1] == 0);
    CHECK(lm3_mem_commit(fixed + 2 * UNIT, 2 * UNIT, LM3_RW) == -1);     /* past its end */
    CHECK(!lm3_mem_unmap(f) && in_use() == 0);

    /* the watch */
    void *list[64];
    size_t n;
    unsigned char *w = lm3_mem_map(0, 4 * UNIT, LM3_BACKED | LM3_WATCHED);
    const uintptr_t W = (uintptr_t)w;
    CHECK(w && lm3_mem_is_watched(W, 4 * UNIT) && !lm3_mem_is_watched(W, 5 * UNIT));
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, list, 64, &n) && n == 0);
    w[0x5000] = 1;
    CHECK(crashes == 1);
    CHECK(lm3_mem_written(W, 4 * UNIT, 0, list, 64, &n) && n == 4 && list[0] == w + 0x4000 && list[3] == w + 0x7000);
    CHECK(lm3_mem_written(W + 0x5000, 0x1000, 1, list, 64, &n) && n == 1 && list[0] == w + 0x5000);
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, list, 64, &n) && n == 3);
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, list, 64, &n) && n == 0);
    w[0x6000] = 2;                                               /* seen again after the reset */
    w[4 * UNIT - 1] = 3;
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, list, 5, &n) && n == 5 && list[4] == w + 4 * UNIT - 0x4000);   /* room for five of eight */
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, list, 64, &n) && n == 3 && list[2] == w + 4 * UNIT - 0x1000);
    int zero = open("/dev/zero", O_RDONLY);
    CHECK(read(zero, w + 0x8000, 0x100) == -1);                  /* why lm3_mem_touch exists */
    lm3_mem_touch(W + 0x8000, 0x100);
    CHECK(read(zero, w + 0x8000, 0x100) == 0x100);
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, NULL, 0, NULL) && lm3_mem_written(W, 4 * UNIT, 1, list, 64, &n) && n == 0);
    w[0] = 9;
    CHECK(!lm3_mem_commit(W, 0x1000, LM3_RW) && w[0] == 9);
    CHECK(lm3_mem_written(W, 0x1000, 0, list, 64, &n) && n == 0);
    CHECK(!lm3_mem_drop(W, 4 * UNIT) && in_use() == 0 && !lm3_mem_commit(W, 4 * UNIT, LM3_RW));
    w[UNIT] = 1;
    CHECK(lm3_mem_written(W, 4 * UNIT, 1, list, 64, &n) && n == 4 && crashes == 1);
    CHECK(!lm3_mem_unmap(w) && in_use() == 0);

    /* stacks: 1 GB of addresses, memory for what is used, and it comes back */
    for (int i = 0; i < 20; i++) {
        depth_reached = 0;
        CHECK(!lm3_thread_start(use_stack, NULL, (size_t)1 << 30));
        for (int k = 0; k < 5000 && !depth_reached; k++) usleep(1000);
        CHECK(depth_reached == 10001);
        usleep(2000);
    }
    CHECK(in_use() < 3 * 800);                                   /* 41 MB each, at most the last two or three */
    unsigned char *s = lm3_mem_map(0, 16 * UNIT, LM3_STACK);
    const int with = in_use();
    s[0] = 1;
    CHECK(in_use() > with && crashes == 1);
    s[-1] = 1;                                                   /* the guard: an overflow is a crash */
    CHECK(crashes == 2);
    CHECK(!lm3_mem_unmap(s));
    puts("memory ok");
    return 0;
}
