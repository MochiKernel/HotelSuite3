/* fiber.c, for x86-64 (build.sh runs it through Rosetta) */
#include "check.h"
#include "fiber.h"
#include <stdint.h>
#include <stdlib.h>
#include <xmmintrin.h>

static lm3_fiber *thread, *one, *two;
static int steps[64], n;
static double total;

static __attribute__((noinline)) double work(double x) { return x * 1.5 + 1; }
static void run(void *arg) {
    const int me = *(int *)arg;
    _Alignas(16) volatile float four[4] = {1, 2, 3, 4};          /* an aligned move faults on a stack that is 8 off */
    _mm_store_ps((float *)four, _mm_add_ps(_mm_load_ps((const float *)four), _mm_set1_ps(1)));
    CHECK(four[3] == 5 && (uintptr_t)four % 16 == 0);
    lm3_fiber *self = me == 1 ? one : two, *other = me == 1 ? two : one;
    double x = me;
    for (int i = 0;; i++) {
        steps[n++] = me * 100 + i;
        x = work(x);
        total += x;
        lm3_fiber_switch(self, i == 4 ? thread : other);
    }
}

int main(void) {
    static int names[2] = {1, 2};
    char *a = malloc(1 << 16), *b = malloc(1 << 16);
    const unsigned rounding = _mm_getcsr();
    thread = lm3_fiber_of_thread();
    one = lm3_fiber_new(a, 1 << 16, run, &names[0]);
    two = lm3_fiber_new(b + 8, (1 << 16) - 8, run, &names[1]);
    _mm_setcsr(rounding | _MM_ROUND_TOWARD_ZERO);                /* this thread's from here on; the fibers keep theirs */
    lm3_fiber_switch(thread, one);
    CHECK(n == 9);
    for (int i = 0; i < n; i++) CHECK(steps[i] == (i % 2 + 1) * 100 + i / 2);
    CHECK((_mm_getcsr() & _MM_ROUND_MASK) == _MM_ROUND_TOWARD_ZERO);
    lm3_fiber_switch(thread, two);
    CHECK(n == 10 && steps[9] == 204);
    CHECK(total > 0);
    lm3_fiber_free(one), lm3_fiber_free(two), lm3_fiber_free(thread);
    free(a), free(b);
    puts("fiber ok");
    return 0;
}
