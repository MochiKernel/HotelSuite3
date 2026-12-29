/* What the game was doing around a change of floor (the elevator), for log.txt.

   A static recompilation has no system calls to log: the game calls SDK functions (nn::fs, nn::os, nvn...), and Affogato
   answers those. So that is what is traced. Each thread keeps its last calls in memory. When the floor changes, or the game
   has not read the pad for STALL seconds, they are written out: by the time a new floor is known the load is over, so what
   led up to it has to come from memory. After a change the calls also go straight into the log for LIVE seconds.

   Functions called thousands of times a frame (locks, memcpy, draw commands) are not kept: they would push out the rest. */
#include "trace.h"
#include "log.h"
#include "shader_fallback.h"
#include <stdatomic.h>
#include <string.h>
#include <time.h>

enum { THREADS = 64, CALLS = 48, SYMBOLS = 16384, LIVE = 10, LIVE_LINES = 3000, STALL = 10 };

struct call { const char *name; uint64_t x0, x1, from, ms; };
static struct ring { struct call call[CALLS]; atomic_uint n; } rings[THREADS];
static atomic_int threads;
static _Thread_local int mine;            /* this thread's ring + 1; 0: none yet; -1: there were too many */
static atomic_schar kind[SYMBOLS];        /* 0 not looked at, 1 kept, 2 too frequent */
static atomic_int floor_now = LM3_NO_FLOOR, live_lines;
static atomic_ullong live_until, last_alive;
static atomic_int stalled;

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static int frequent(const char *name) {
    static const char *const parts[] = {"mem", "str", "wcs", "nvnCommandBuffer", "nvnQueue", "nvnTexture", "nvnBuffer", "nvnSync",
        "Mutex", "Lock", "ConditionVariable", "LightEvent", "Semaphore", "Tls", "GetSystemTick", "GetTick", "GetCurrentThread",
        "YieldThread", "SleepThread", "BusyMutex", "__cxa", "pthread", "Npad", "SixAxis", "Vibration", "Atomic"};
    /* the C library's names begin with these; elsewhere in a name they mean something else (nn::mem, ...) */
    for (int i = 0; i < 3; i++) if (!strncmp(name, parts[i], 3)) return 1;
    for (size_t i = 3; i < sizeof parts / sizeof *parts; i++) if (strstr(name, parts[i])) return 1;
    return 0;
}

void lm3_trace_import(int sym, const char *name, uint64_t x0, uint64_t x1, uint64_t from) {
    if (sym < 0 || sym >= SYMBOLS || !name) return;
    int k = atomic_load_explicit(&kind[sym], memory_order_relaxed);
    if (!k) atomic_store_explicit(&kind[sym], (signed char)(k = frequent(name) ? 2 : 1), memory_order_relaxed);
    if (k == 2) return;
    if (!mine) {
        const int t = atomic_fetch_add(&threads, 1);
        mine = t < THREADS ? t + 1 : -1;
    }
    const uint64_t ms = now_ms();
    if (mine > 0) {
        struct ring *r = &rings[mine - 1];
        const unsigned n = atomic_load_explicit(&r->n, memory_order_relaxed);
        r->call[n % CALLS] = (struct call){name, x0, x1, from, ms};
        atomic_store_explicit(&r->n, n + 1, memory_order_release);
    }
    if (ms < atomic_load_explicit(&live_until, memory_order_relaxed) && atomic_fetch_sub(&live_lines, 1) > 0)
        lm3_log("call: t%d %s(%#llx, %#llx) from %#llx", mine, name, (unsigned long long)x0, (unsigned long long)x1, (unsigned long long)from);
}

void lm3_trace_dump(const char *why) {
    const uint64_t now = now_ms();
    int count = atomic_load(&threads);
    if (count > THREADS) count = THREADS;
    lm3_log("trace: %s: the last SDK calls of %d threads", why, count);
    for (int t = 0; t < count; t++) {
        /* the thread may go on meanwhile: a line can then be newer than the one after it, which does no harm here */
        const unsigned n = atomic_load_explicit(&rings[t].n, memory_order_acquire);
        for (unsigned i = n > CALLS ? n - CALLS : 0; i < n; i++) {
            const struct call c = rings[t].call[i % CALLS];
            if (c.name) lm3_log("trace:   t%d %6llu ms ago %s(%#llx, %#llx) from %#llx", t + 1, (unsigned long long)(now > c.ms ? now - c.ms : 0),
                                c.name, (unsigned long long)c.x0, (unsigned long long)c.x1, (unsigned long long)c.from);
        }
    }
}

void lm3_trace_stack(const char *what, uint64_t fn, uint64_t lr, uint64_t fp, uint64_t sp) {
    lm3_log("stack: %s: in f_%llx, called from %#llx", what, (unsigned long long)fn, (unsigned long long)lr);
    /* a frame is {the caller's frame, the return address}; frames only go up, and stay within 8 MB of the stack pointer */
    for (int i = 0; i < 32 && fp >= sp && fp - sp < 8u << 20 && !(fp & 7); i++) {
        const uint64_t *frame = (const uint64_t *)(uintptr_t)fp;
        if (!frame[1]) break;
        lm3_log("stack:   #%d %#llx", i, (unsigned long long)frame[1]);
        if (frame[0] <= fp) break;
        fp = frame[0];
    }
}

const char *lm3_floor_name(int floor) {
    static const char *const names[] = {"B2", "B1", "1F", "2F", "3F", "4F", "5F", "6F", "7F", "8F", "9F", "10F", "11F", "12F", "13F", "14F", "15F"};
    return floor >= 0 && floor < (int)(sizeof names / sizeof *names) ? names[floor] : "none";
}
int lm3_floor(void) { return atomic_load_explicit(&floor_now, memory_order_relaxed); }

int lm3_trace_floor(int floor) {
    char what[64];
    if (floor < 0 || floor > 16) floor = LM3_NO_FLOOR;
    const int before = atomic_exchange(&floor_now, floor);
    if (before == floor) return 0;
    strcpy(what, "floor ");
    strcat(strcat(strcat(what, lm3_floor_name(before)), " -> "), lm3_floor_name(floor));
    lm3_log("%s, %llu draws left out so far", what, lm3_draws_left_out());
    lm3_trace_dump(what);
    atomic_store(&live_lines, LIVE_LINES);
    atomic_store(&live_until, now_ms() + LIVE * 1000);
    return 1;
}

void lm3_trace_alive(void) {
    atomic_store_explicit(&last_alive, now_ms(), memory_order_relaxed);
    if (atomic_exchange(&stalled, 0)) lm3_log("trace: the game reads the pad again");
}

/* On the log's writer thread. A long load looks the same as a hang here: the line that says it goes on tells them apart. */
static void watch(void) {
    const uint64_t last = atomic_load(&last_alive);
    if (!last || now_ms() - last < STALL * 1000 || atomic_exchange(&stalled, 1)) return;
    lm3_trace_dump("the game has not read the pad for 10 seconds (a hang, or a long load)");
}
void lm3_trace_start(void) { lm3_log_each_second = watch; }
