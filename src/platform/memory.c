/* The console's memory for the game and its threads.

   An anonymous mmap on the PS5, and a thread's stack from its C library, come out of the 720 MB of "flexible" memory that
   also holds the loaded program. The game wants gigabytes, so everything here is "direct" memory: addresses are reserved,
   and physical memory is mapped into them in units of 64 KB. Three things need a fault handler:

     stacks     The translated code uses the host's stack for every call, so Affogato gives the game's main thread 1 GB and
                each fiber 256 MB. Only what is used gets memory: a fault below the part that has some extends it.
     the watch  The renderer asks which pages of the game's heap were written since it last asked (textures, buffers). Pages
                are read-only until the first write, which faults and is noted. The idea and the rules are those of
                Affogato's macOS code (plat_posix.c, GPL-3.0): the console's pages are 16 KB too, four of the game's.
     the rest   goes on to the handler that was there before: a crash.

   shortcut: a protection the game sets inside a watched range is lost at the next write to that page. */
#include "memory.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* <ps5platform/kernel.h>, declared here so that the tests can stand in for the kernel on a Mac */
int32_t sceKernelAllocateDirectMemory(int64_t from, int64_t to, size_t size, size_t align, int type, int64_t *start);
int32_t sceKernelReleaseDirectMemory(int64_t start, size_t size);
int32_t sceKernelMapDirectMemory(void **at, size_t size, int protection, int flags, int64_t start, size_t align);
int64_t sceKernelGetDirectMemorySize(void);
int32_t sceKernelReserveVirtualRange(void **at, size_t size, int flags, size_t align);
int32_t sceKernelMunmap(void *at, size_t size);
int32_t sceKernelMprotect(const void *at, size_t size, int protection);
int32_t sceKernelQueryMemoryProtection(void *at, void **start, void **end, uint32_t *protection);

#define UNIT ((uintptr_t)0x10000)
#define PAGE ((uintptr_t)0x4000)
#define GUEST_PAGE ((uintptr_t)0x1000)
#define DOWN(x, to) ((uintptr_t)(x) & ~((to) - 1))
#define UP(x, to) DOWN((uintptr_t)(x) + (to) - 1, to)
#ifndef LM3_MEM_HINT
#define LM3_MEM_HINT 0x1000000000ull        /* 64 GB: clear of the program, the C heap (128 GB) and the graphics driver (256 GB on) */
#endif
#define DRIVER_LO 0x4000000000ull
#define DRIVER_HI 0x7000000000ull           /* its range ends at 512 GB, but it fills it from the bottom; the game's image is at 452 GB */
enum { FIXED = 0x10, CPU_ONLY = 12, RANGES = 2048, STACK_FIRST = 4, STACK_STEP = 4, LARGEST = 1 << 14 };   /* the last three in units */

struct range {
    uintptr_t base;
    size_t size;                 /* 0: the slot is free. Set last when a range is made, cleared first when it goes */
    int what;
    volatile int lock;           /* for `unit` and `written`; a spin lock, because the fault handler takes it */
    uint32_t *unit;              /* its physical memory: address / 64 KB + 1, or 0 for none */
    uint8_t *written;            /* watched: a byte for each page, a bit for each of the game's four pages in it */
};
static struct range ranges[RANGES];
static int slots;                                                   /* those ever used are below this */
static pthread_mutex_t slots_lock = PTHREAD_MUTEX_INITIALIZER;      /* taking and freeing a slot */

static struct range *find(uintptr_t at) {
    const int n = __atomic_load_n(&slots, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        const size_t size = __atomic_load_n(&ranges[i].size, __ATOMIC_ACQUIRE);
        if (size && at - ranges[i].base < size) return &ranges[i];
    }
    return NULL;
}
static struct range *find_all(uintptr_t at, size_t size) {
    struct range *r = size ? find(at) : NULL;
    return r && at + size - r->base <= r->size ? r : NULL;
}
static void lock(struct range *r) { while (__atomic_exchange_n(&r->lock, 1, __ATOMIC_ACQUIRE)) sched_yield(); }
static void unlock(struct range *r) { __atomic_store_n(&r->lock, 0, __ATOMIC_RELEASE); }

/* ---- units; the range is locked, or not known to anyone yet ---- */

/* Zeroed memory for every unit of [first, end) that has none. No allocation here: the fault handler calls it. */
static int back(struct range *r, size_t first, size_t end) {
    for (size_t u = first; u < end;) {
        if (r->unit[u]) { u++; continue; }
        size_t n = 1;
        while (u + n < end && n < LARGEST && !r->unit[u + n]) n++;
        int64_t from = 0;
        /* in pieces when there is not that much in one place */
        while (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), n * UNIT, UNIT, CPU_ONLY, &from)) {
            if (n == 1) return -1;
            n = (n + 1) / 2;
        }
        void *const want = (void *)(r->base + u * UNIT);
        void *at = want;
        if (sceKernelMapDirectMemory(&at, n * UNIT, LM3_RW, FIXED, from, UNIT) || at != want) {
            sceKernelReleaseDirectMemory(from, n * UNIT);
            return -1;
        }
        memset(want, 0, n * UNIT);          /* it comes as its last user left it */
        for (size_t i = 0; i < n; i++) r->unit[u + i] = (uint32_t)(from / (int64_t)UNIT) + 1 + (uint32_t)i;
        u += n;
    }
    return 0;
}

/* How many units from u on, below end, have memory that lies in one piece */
static size_t piece(const struct range *r, size_t u, size_t end) {
    size_t n = 1;
    while (u + n < end && r->unit[u + n] == r->unit[u] + n) n++;
    return n;
}
static void unback(struct range *r, size_t first, size_t end, int keep_addresses) {
    for (size_t u = first; u < end;) {
        if (!r->unit[u]) { u++; continue; }
        const size_t n = piece(r, u, end);
        void *at = (void *)(r->base + u * UNIT);
        sceKernelMunmap(at, n * UNIT);
        if (keep_addresses) sceKernelReserveVirtualRange(&at, n * UNIT, FIXED, UNIT);
        sceKernelReleaseDirectMemory((int64_t)(r->unit[u] - 1) * (int64_t)UNIT, n * UNIT);
        memset(&r->unit[u], 0, n * sizeof *r->unit);
        u += n;
    }
}

/* Protection for what has memory in [lo, hi). Access is given to every page the range touches and taken only from those it
   covers whole: the game's pages are 4 KB, and what it may reach it must reach. */
static int protect(struct range *r, uintptr_t lo, uintptr_t hi, int protection) {
    if (protection & LM3_WRITE) lo = DOWN(lo, PAGE), hi = UP(hi, PAGE);
    else lo = UP(lo, PAGE), hi = DOWN(hi, PAGE);
    int bad = 0;
    while (lo < hi) {
        size_t u = (lo - r->base) / UNIT;
        const size_t end = (UP(hi, UNIT) - r->base) / UNIT;
        const int has = r->unit[u] != 0;
        while (u < end && (r->unit[u] != 0) == has) u++;
        uintptr_t to = r->base + u * UNIT;
        if (to > hi) to = hi;
        if (has && sceKernelMprotect((void *)lo, to - lo, protection)) bad = -1;
        lo = to;
    }
    return bad;
}

/* ---- the watch; the range is locked ---- */

static void mark(struct range *r, uintptr_t lo, uintptr_t hi) {     /* written, and writable */
    lo = DOWN(lo, PAGE), hi = UP(hi, PAGE);
    memset(r->written + (lo - r->base) / PAGE, 0xf, (hi - lo) / PAGE);
    protect(r, lo, hi, LM3_RW);
}
static void clean(struct range *r, uintptr_t lo, uintptr_t hi) {    /* not written; a page loses its write access whole */
    for (uintptr_t g = DOWN(lo, GUEST_PAGE); g < hi; g += GUEST_PAGE)
        r->written[(g - r->base) / PAGE] &= (uint8_t)~(1u << (g % PAGE / GUEST_PAGE));
    protect(r, DOWN(lo, PAGE), UP(hi, PAGE), LM3_READ);
}

int lm3_mem_is_watched(uintptr_t at, size_t size) {
    const struct range *r = find_all(at, size);
    return r && r->written;
}

int lm3_mem_written(uintptr_t at, size_t size, int reset, void **list, size_t room, size_t *count) {
    struct range *r = find_all(at, size);
    size_t n = 0;
    if (!r || !r->written) return 0;
    lock(r);
    if (!list) clean(r, at, at + size);
    else {
        uintptr_t run = 0;                  /* pages next to each other lose their access in one call */
        for (uintptr_t page = DOWN(at, PAGE);; page += PAGE) {
            int cleaned = 0;
            const int more = page < at + size && n < room;
            uint8_t *bits = &r->written[(page - r->base) / PAGE];
            for (uintptr_t g = page; more && *bits && g < page + PAGE && n < room; g += GUEST_PAGE) {
                const uint8_t bit = (uint8_t)(1u << (g % PAGE / GUEST_PAGE));
                if (g + GUEST_PAGE <= at || g >= at + size || !(*bits & bit)) continue;
                list[n++] = (void *)g;
                if (reset) *bits &= (uint8_t)~bit, cleaned = 1;
            }
            if (cleaned && !run) run = page;
            if (!cleaned && run) protect(r, run, page, LM3_READ), run = 0;
            if (!more) break;
        }
    }
    unlock(r);
    if (count) *count = n;
    return 1;
}

void lm3_mem_touch(uintptr_t at, size_t size) {
    struct range *r = size ? find(at) : NULL;
    if (!r) return;
    const uintptr_t end = at + size - r->base > r->size ? r->base + r->size : at + size;
    if (r->written) {
        lock(r);
        mark(r, at, end);
        unlock(r);
    } else if (r->what & LM3_STACK) {       /* the handler does the rest */
        for (uintptr_t a = at; a < end; a = DOWN(a, UNIT) + UNIT) (void)*(volatile char *)a;
    }
}

/* ---- ranges ---- */

void *lm3_mem_map(uintptr_t at, size_t size, int what) {
    size = UP(size, UNIT);
    if (!size || at % UNIT) return NULL;
    if (what & LM3_STACK) size += UNIT;     /* the guard */
    const size_t units = size / UNIT;
    uint32_t *unit = calloc(units, sizeof *unit);
    uint8_t *written = what & LM3_WATCHED ? calloc(size / PAGE, 1) : NULL;
    void *place = (void *)(at ? at : (uintptr_t)LM3_MEM_HINT);
    if (!unit || (what & LM3_WATCHED && !written)) goto no;
    if (sceKernelReserveVirtualRange(&place, size, 0, UNIT)) goto no;       /* a hint: elsewhere when something is there */
    if (at ? place != (void *)at : (uintptr_t)place + size > DRIVER_LO && (uintptr_t)place < DRIVER_HI) {
        sceKernelMunmap(place, size);
        goto no;
    }

    struct range new = {.base = (uintptr_t)place, .what = what, .unit = unit, .written = written};
    size_t first = 0;
    if (what & LM3_STACK) first = units > STACK_FIRST + 1 ? units - STACK_FIRST : 1;
    if (what & (LM3_STACK | LM3_BACKED) && back(&new, first, units)) goto undo;
    if (written) sceKernelMprotect(place, size, LM3_READ);

    pthread_mutex_lock(&slots_lock);
    int i = 0;
    while (i < slots && ranges[i].size) i++;
    if (i < RANGES) {
        ranges[i].base = new.base, ranges[i].what = what, ranges[i].unit = unit, ranges[i].written = written;
        __atomic_store_n(&ranges[i].size, size, __ATOMIC_RELEASE);
        if (i == slots) __atomic_store_n(&slots, i + 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&slots_lock);
    if (i < RANGES) return (char *)place + (what & LM3_STACK ? UNIT : 0);
undo:
    unback(&new, 0, units, 0);
    sceKernelMunmap(place, size);
no:
    free(unit);
    free(written);
    errno = ENOMEM;
    return NULL;
}

int lm3_mem_unmap(void *start) {
    struct range *r = find((uintptr_t)start);
    if (!r || (uintptr_t)start != r->base + (r->what & LM3_STACK ? UNIT : 0)) return -1;
    const size_t size = r->size;
    pthread_mutex_lock(&slots_lock);
    lock(r);
    unback(r, 0, size / UNIT, 0);
    sceKernelMunmap((void *)r->base, size);
    free(r->unit);
    free(r->written);
    r->unit = NULL, r->written = NULL;
    __atomic_store_n(&r->size, 0, __ATOMIC_RELEASE);
    unlock(r);
    pthread_mutex_unlock(&slots_lock);
    return 0;
}

int lm3_mem_commit(uintptr_t at, size_t size, int protection) {
    struct range *r = find_all(at, size);
    if (!r) return -1;
    lock(r);
    int bad = back(r, (at - r->base) / UNIT, (UP(at + size, UNIT) - r->base) / UNIT);
    if (bad) {}
    else if (r->written && protection & LM3_WRITE) clean(r, at, at + size);     /* newly committed is not written, as on Windows */
    else bad = protect(r, at, at + size, protection);
    unlock(r);
    return bad;
}

int lm3_mem_protect(uintptr_t at, size_t size, int protection) {
    struct range *r = find_all(at, size);
    int bad = 0;
    if (!r) {                               /* not ours: the program itself, the C heap */
        const uintptr_t lo = protection & LM3_WRITE ? DOWN(at, PAGE) : UP(at, PAGE);
        const uintptr_t hi = protection & LM3_WRITE ? UP(at + size, PAGE) : DOWN(at + size, PAGE);
        return hi > lo && sceKernelMprotect((void *)lo, hi - lo, protection) ? -1 : 0;
    }
    lock(r);
    if (r->written && protection & LM3_WRITE) mark(r, at, at + size);
    else bad = protect(r, at, at + size, protection);
    unlock(r);
    return bad;
}

int lm3_mem_drop(uintptr_t at, size_t size) {
    struct range *r = find_all(at, size);
    if (!r) return -1;
    const uintptr_t end = at + size;
    lock(r);
    size_t first = (UP(at, UNIT) - r->base) / UNIT, last = (DOWN(end, UNIT) - r->base) / UNIT;
    for (size_t u = (at - r->base) / UNIT; u <= (end - 1 - r->base) / UNIT; u++) {   /* units only partly inside are cleared */
        if (!r->unit[u] || (u >= first && u < last)) continue;
        const uintptr_t unit = r->base + u * UNIT, lo = at > unit ? at : unit, hi = end < unit + UNIT ? end : unit + UNIT;
        if (r->written) mark(r, lo, hi);
        else protect(r, lo, hi, LM3_RW);
        memset((void *)lo, 0, hi - lo);
    }
    if (last > first) unback(r, first, last, 1);
    unlock(r);
    return 0;
}

int lm3_mem_query(uintptr_t at, uintptr_t *start, uintptr_t *end, int *protection) {
    void *lo = NULL, *hi = NULL;
    uint32_t bits = 0;
    struct range *r = find(at);
    *start = DOWN(at, GUEST_PAGE), *end = *start + GUEST_PAGE, *protection = LM3_NONE;
    if (r) {
        lock(r);
        const size_t units = r->size / UNIT, u = (at - r->base) / UNIT;
        size_t from = u, to = u + 1;
        const int has = r->unit[u] != 0;
        while (from && (r->unit[from - 1] != 0) == has) from--;
        while (to < units && (r->unit[to] != 0) == has) to++;
        *start = r->base + from * UNIT, *end = r->base + to * UNIT;
        unlock(r);
        if (!has) return 1;
    }
    if (sceKernelQueryMemoryProtection((void *)at, &lo, &hi, &bits)) return 0;
    if (!r || (uintptr_t)lo > *start) *start = (uintptr_t)lo;
    if ((uintptr_t)hi > at && (!r || (uintptr_t)hi < *end)) *end = (uintptr_t)hi;
    *protection = (int)(bits & LM3_RW);
    /* a watched page is the game's to write, whatever it is just now */
    if (r && r->written && *protection == LM3_READ) *protection = LM3_RW;
    return 2;
}

/* ---- faults ---- */

static struct sigaction before[2];
void (*lm3_mem_lost)(int, siginfo_t *, void *);

/* A fault where nothing is wrong any more: another thread's fault put it right a moment ago. Over and over at one address it
   is something else (a jump into data), and a crash. */
static int again(uintptr_t at) {
    static volatile uintptr_t last;
    static volatile int times;
    if (last != at) last = at, times = 0;
    return __atomic_add_fetch(&times, 1, __ATOMIC_RELAXED) < 100;
}

static void on_fault(int sig, siginfo_t *info, void *context) {
    const uintptr_t at = (uintptr_t)info->si_addr;
    struct range *r = find(at);
    int done = 0;
    if (r) {
        const int error = errno;
        size_t u = (at - r->base) / UNIT;
        lock(r);
        if (r->written && r->unit[u]) {
            done = r->written[(at - r->base) / PAGE] != 0xf || again(at);
            if (done) mark(r, at, at + 1);
        }
        else if (r->what & LM3_STACK && u) {        /* unit 0 is the guard: an overflow */
            size_t top = u, low = u > STACK_STEP ? u - (STACK_STEP - 1) : 1;
            const size_t units = r->size / UNIT;
            while (top < units && !r->unit[top]) top++;
            done = top == u ? again(at) : !back(r, low, top);
        }
        unlock(r);
        errno = error;
    }
    if (done) return;
    if (lm3_mem_lost) lm3_mem_lost(sig, info, context);
    const struct sigaction *old = &before[sig == SIGBUS];
    if (old->sa_flags & SA_SIGINFO && old->sa_sigaction) old->sa_sigaction(sig, info, context);
    else if (old->sa_handler != SIG_DFL && old->sa_handler != SIG_IGN) old->sa_handler(sig);
    else signal(sig, SIG_DFL);                      /* the instruction faults again, without us */
}

void lm3_mem_catch(void) {
    struct sigaction ours, now;
    memset(&ours, 0, sizeof ours);
    ours.sa_sigaction = on_fault;
    ours.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&ours.sa_mask);
    for (int i = 0; i < 2; i++) {
        const int sig = i ? SIGBUS : SIGSEGV;
        if (sigaction(sig, NULL, &now) || (now.sa_flags & SA_SIGINFO && now.sa_sigaction == on_fault)) continue;
        before[i] = now;
        sigaction(sig, &ours, NULL);
    }
}

enum { SIGNAL_STACK = 128 << 10 };
static __thread void *signal_stack;
void lm3_mem_signal_stack(void) {
    if (signal_stack || !(signal_stack = malloc(SIGNAL_STACK))) return;
    const stack_t s = {.ss_sp = signal_stack, .ss_size = SIGNAL_STACK};
    sigaltstack(&s, NULL);
}
static void signal_stack_end(void) {
    const stack_t none = {.ss_size = SIGNAL_STACK, .ss_flags = SS_DISABLE};
    sigaltstack(&none, NULL);
    free(signal_stack);
    signal_stack = NULL;
}

/* ---- threads ---- */

/* A thread cannot free the stack it runs on. The next one started joins those that have ended and frees theirs. */
struct thread {
    struct thread *next;
    pthread_t id;
    void *stack, *(*run)(void *), *arg;
    int ended;
};
static struct thread *threads;
static pthread_mutex_t threads_lock = PTHREAD_MUTEX_INITIALIZER;

static void *thread_main(void *p) {
    struct thread *t = p;
    lm3_mem_signal_stack();
    t->run(t->arg);
    signal_stack_end();
    __atomic_store_n(&t->ended, 1, __ATOMIC_RELEASE);
    return NULL;
}

int lm3_thread_start(void *(*run)(void *), void *arg, size_t stack) {
    struct thread *t = calloc(1, sizeof *t);
    pthread_attr_t with;
    if (!t) return ENOMEM;
    stack = UP(stack, UNIT);
    pthread_mutex_lock(&threads_lock);
    for (struct thread **p = &threads; *p;) {
        struct thread *old = *p;
        if (!__atomic_load_n(&old->ended, __ATOMIC_ACQUIRE)) { p = &old->next; continue; }
        *p = old->next;
        pthread_join(old->id, NULL);
        lm3_mem_unmap(old->stack);
        free(old);
    }
    t->run = run, t->arg = arg;
    int error = ENOMEM;
    if ((t->stack = lm3_mem_map(0, stack, LM3_STACK))) {
        pthread_attr_init(&with);
        error = pthread_attr_setstack(&with, t->stack, stack);
        if (!error) error = pthread_create(&t->id, &with, thread_main, t);
        pthread_attr_destroy(&with);
    }
    if (error) {
        if (t->stack) lm3_mem_unmap(t->stack);
        free(t);
    } else t->next = threads, threads = t;
    pthread_mutex_unlock(&threads_lock);
    return error;
}
