/* The shader cache over several runs of the program (each a process of its own): what one wrote the next one has. */
#include "cache_writer.h"
#include "log.h"
#include "check.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { THREADS = 8, EACH = 400 };
static const char *dir;
static char path[8][500];
static const char *at(int i, const char *name) { snprintf(path[i], sizeof path[i], "%s/%s", dir, name); return path[i]; }

static void has(const char *name, const char *want) {
    size_t n = 0;
    char *got = lm3_cache_get(at(0, name), &n);
    CHECK(!want == !got);
    if (want) CHECK(n == strlen(want) && !memcmp(got, want, n));
    free(got);
}
static void put(const char *name, int append, const char *text) { lm3_cache_put(at(1, name), append, text, strlen(text)); }
static void file(const char *name, const char *text) {
    FILE *f = fopen(at(2, name), "wb");
    CHECK(f && fputs(text, f) >= 0 && !fclose(f));
}
static off_t used(const char *name) {      /* without the room after it */
    FILE *f = fopen(at(3, name), "rb");
    off_t n = 0, end = 0;
    CHECK(f);
    for (int c; (c = getc(f)) != EOF;) if (n++, c) end = n;
    fclose(f);
    return end;
}

static void *many(void *arg) {
    const int k = (int)(size_t)arg;
    char p[500], big[3000];
    for (int i = 0; i < EACH; i++) {
        size_t n;
        lm3_cost_begin();
        lm3_cost(LM3_LOOK), lm3_cost(LM3_TRANSLATE), lm3_cost(LM3_COMPILE);
        snprintf(p, sizeof p, "%s/spv/%d_%d", dir, k, i);
        memset(big, 'a' + i % 26, sizeof big);
        lm3_cache_put(p, 0, "old", 3);
        lm3_cache_put(p, 0, big, 1 + (size_t)i * 7);
        char *got = lm3_cache_get(p, &n);              /* at once, written or not */
        CHECK(got && n == 1 + (size_t)i * 7 && !memcmp(got, big, n));
        free(got);
        snprintf(p, sizeof p, "%s/stage/%d.var", dir, i);      /* all threads add to the same ones */
        lm3_cache_put(p, 1, &(char){(char)('0' + k)}, 1);
    }
    return NULL;
}
static void check_many(void) {
    char p[500];
    size_t n;
    for (int k = 0; k < THREADS; k++) for (int i = 0; i < EACH; i++) {
        snprintf(p, sizeof p, "%s/spv/%d_%d", dir, k, i);
        char *got = lm3_cache_get(p, &n);
        CHECK(got && n == 1 + (size_t)i * 7 && got[0] == 'a' + i % 26 && got[n - 1] == got[0]);
        free(got);
    }
    for (int i = 0; i < EACH; i++) {
        int seen = 0;
        snprintf(p, sizeof p, "%s/stage/%d.var", dir, i);
        char *got = lm3_cache_get(p, &n);
        CHECK(got && n == THREADS);
        for (size_t j = 0; j < n; j++) seen |= 1 << (got[j] - '0');
        CHECK(seen == (1 << THREADS) - 1);
        free(got);
    }
}

static void first(void) {
    pthread_t t[THREADS];
    has("spv/old", "from an old file");
    has("spv/none", NULL);
    put("stage/old.var", 1, "+new");
    has("stage/old.var", "listed+new");
    for (size_t i = 0; i < THREADS; i++) CHECK(!pthread_create(&t[i], NULL, many, (void *)i));
    for (int i = 0; i < THREADS; i++) pthread_join(t[i], NULL);
    check_many();
    CHECK(lm3_cache_drain(20000) == 0);
    check_many();
    put("spv/last", 0, "the last one");
    CHECK(lm3_cache_drain(5000) == 0);
    lm3_cost_report();
}
static void second(void) {
    check_many();
    has("spv/old", "from an old file");
    has("stage/old.var", "listed+new");
    has("spv/last", "the last one");
}
static void third(void) {      /* the index ends in half a record: the last piece is gone, the rest is there, and it goes on */
    check_many();
    has("spv/last", NULL);
    put("spv/last", 0, "made again");
    CHECK(lm3_cache_drain(5000) == 0);
}
static void fourth(void) { check_many(); has("spv/last", "made again"); }
static void fifth(void) { has("spv/last", NULL); has("stage/old.var", "listed+new"); put("spv/last", 0, "once more"); has("spv/last", "once more"); }      /* its data is damaged */
static void sixth(void) { has("spv/7_399", NULL); put("spv/7_399", 0, "x"); CHECK(lm3_cache_drain(5000) == 0); has("spv/7_399", "x"); }      /* the data was cut off */
static void nowhere(void) {      /* must not hang or stop */
    size_t n;
    lm3_cache_put("/no/such/folder/spv/file", 0, "x", 1);
    CHECK(!lm3_cache_get("/no/such/folder/spv/file", &n) && !lm3_cache_get("file", &n) && lm3_cache_drain(1000) == 0);
}

static void run(void (*what)(void)) {
    int status;
    fflush(NULL);
    const pid_t child = fork();
    if (!child) {
        CHECK(lm3_log_start(dir) == 0);
        what();
        lm3_log_finish(0);
        _exit(0);
    }
    CHECK(child > 0 && waitpid(child, &status, 0) == child && status == 0);
}
int main(int argc, char **argv) {
    char cache[400];
    (void)argc;
    snprintf(cache, sizeof cache, "%s/cache", argv[1]);
    dir = cache;
    CHECK(!mkdir(cache, 0777) && !mkdir(at(4, "spv"), 0777) && !mkdir(at(4, "stage"), 0777));
    file("spv/old", "from an old file");
    file("stage/old.var", "listed");
    run(first);
    CHECK(!unlink(at(4, "spv/old")));      /* it was read, so it is in the new file */
    run(second);
    CHECK(!truncate(at(4, "shaders.idx"), used("shaders.idx") - 20));
    run(third);
    run(fourth);
    const int f = open(at(4, "shaders.bin"), O_WRONLY);
    CHECK(f >= 0 && pwrite(f, "?", 1, used("shaders.bin") - 3) == 1 && !close(f));
    run(fifth);
    CHECK(!truncate(at(4, "shaders.bin"), 100));
    run(sixth);
    run(nowhere);
    puts("cache_writer: ok");
    return 0;
}
