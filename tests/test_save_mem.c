/* The save data over several runs of the program, each a process of its own that ends where the test says. */
#include "save_mem.h"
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

static char root[400], path[700];
static const char *at(const char *name) { snprintf(path, sizeof path, "%s%s%s", root, *name == '.' ? "" : "/", name); return path; }
static void disk(const char *name, const char *want) {
    char got[100];
    FILE *f = fopen(at(name), "rb");
    CHECK(!want == !f);
    if (!f) return;
    got[fread(got, 1, sizeof got - 1, f)] = 0;
    fclose(f);
    CHECK(!strcmp(got, want));
}
static void write_disk(const char *name, const char *text) {
    FILE *f = fopen(at(name), "wb");
    CHECK(f && fputs(text, f) >= 0 && !fclose(f));
}
static void game(const char *name, const char *want) {      /* what the game reads */
    char got[100] = "";
    struct lm3_save_file *f = lm3_save_open(name, 1);
    CHECK(!want == !f);
    if (!f) return;
    CHECK(lm3_save_is(f, NULL) && lm3_save_size(f) == strlen(want) && lm3_save_read(f, 0, got, sizeof got) == strlen(want) && !strcmp(got, want));
    lm3_save_close(f);
    CHECK(!lm3_save_is(f, NULL));
}
static void put(const char *name, const char *text) {      /* as the game does: made anew */
    if (lm3_save_type(name) == LM3_SAVE_FILE) CHECK(lm3_save_delete(name));
    CHECK(lm3_save_create(name, 0, 0) && !lm3_save_create(name, 0, 0));
    struct lm3_save_file *f = lm3_save_open(name, 6);
    CHECK(f && lm3_save_write(f, 0, text, strlen(text)));
    lm3_save_close(f);
}

static void first(void) {
    char name[256];
    size_t size, files = 0;
    CHECK(lm3_save_mount(root));
    game("a.save", "one"), game("A.SAVE", "one"), game("sub\\b.save", "two"), game("none", NULL);
    CHECK(lm3_save_type("") == LM3_SAVE_FOLDER && lm3_save_type("/sub/") == LM3_SAVE_FOLDER && lm3_save_type("no") == LM3_SAVE_NONE);
    /* not committed: the disk does not know it, and an unmount takes it back */
    put("a.save", "changed"), put("new", "x");
    game("a.save", "changed"), disk("a.save", "one"), disk("new", NULL);
    lm3_save_unmount();
    CHECK(lm3_save_mount(root));
    game("a.save", "one"), game("new", NULL);
    /* a write past the end, in an open file, and a shorter size; what was committed before is not touched by it */
    struct lm3_save_file *f = lm3_save_open("a.save", 6);
    CHECK(lm3_save_write(f, 5, "!", 1) && lm3_save_size(f) == 6);
    char got[6];
    CHECK(lm3_save_read(f, 0, got, 6) == 6 && !memcmp(got, "one\0\0!", 6) && lm3_save_read(f, 6, got, 1) == 0 && lm3_save_read(f, 4, got, 9) == 2);
    CHECK(lm3_save_resize(f, 2) && lm3_save_size(f) == 2 && lm3_save_commit() == 1);      /* open for writing: refused */
    lm3_save_close(f);
    game("a.save", "on");
    /* an autosave: the older copy goes, the newer takes its name, a new one is made */
    put("b", "old"), CHECK(lm3_save_commit() == 0);
    CHECK(lm3_save_rename("a.save", "c") && !lm3_save_rename("a.save", "d") && !lm3_save_rename("c", "b"));
    put("a.save", "three");
    CHECK(!lm3_save_delete("sub") && lm3_save_delete("sub/b.save") && lm3_save_delete("sub"));
    CHECK(lm3_save_create("deep", 0, 1) && lm3_save_create("deep/er", 0, 1));
    put("deep/er/file", "in");
    CHECK(lm3_save_commit() == 0);
    put("a.save", "after the commit");      /* must not get into it */
    CHECK(lm3_save_drain(5000) == 0);
    for (int i = 0; lm3_save_list("", i, name, &size); i++) files++;
    CHECK(files == 4 && lm3_save_list("deep", 0, name, &size) == LM3_SAVE_FOLDER && !strcmp(name, "er"));
    CHECK(lm3_save_list("DEEP/er", 0, name, &size) == LM3_SAVE_FILE && size == 2 && !strcmp(name, "file") && !lm3_save_list("deep/er", 1, name, &size));
    for (int i = 0; i < 500 && !access(at(".pending"), F_OK); i++) usleep(10000);
    usleep(100000);
}
static void second(void) {
    CHECK(lm3_save_mount(root));
    game("a.save", "three"), game("b", "old"), game("c", "on"), game("deep/er/file", "in");
    CHECK(lm3_save_type("sub") == LM3_SAVE_NONE);
}
static void killed(void) {      /* ends as soon as the commit is safe, whether its files have their places or not */
    CHECK(lm3_save_mount(root));
    static char text[8];
    for (int i = 0; i < 30; i++) {
        char name[20];
        snprintf(name, sizeof name, "many%d", i), snprintf(text, sizeof text, "%d", i);
        put(name, text);
    }
    CHECK(lm3_save_delete("b") && lm3_save_commit() == 0 && lm3_save_drain(5000) == 0);
}
static void after_killed(void) {
    CHECK(lm3_save_mount(root));
    game("many0", "0"), game("many29", "29"), game("b", NULL), game("a.save", "three");
    disk("many29", "29"), disk("b", NULL), disk(".pending", NULL);
}
static void damaged(void) { CHECK(lm3_save_mount(root)); game("a.save", "three"), disk(".pending", NULL); }

static void *autosave(void *arg) {
    for (int i = 0; i < 300; i++) {
        char name[20], text[40];
        snprintf(name, sizeof name, "slot%d", (int)(size_t)arg), snprintf(text, sizeof text, "%d", i);
        put(name, text), game(name, text);
        while (lm3_save_commit()) usleep(100);      /* another one has its file open */
    }
    return NULL;
}
static void busy(void) {
    pthread_t t[4];
    CHECK(lm3_save_mount(root));
    for (size_t i = 0; i < 4; i++) CHECK(!pthread_create(&t[i], NULL, autosave, (void *)i));
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    CHECK(lm3_save_commit() == 0 && lm3_save_drain(20000) == 0);
}
static void after_busy(void) { CHECK(lm3_save_mount(root)); for (int i = 0; i < 4; i++) { char n[20]; snprintf(n, sizeof n, "slot%d", i); game(n, "299"), disk(n, "299"); } }
static void missing(void) { CHECK(!lm3_save_mount("/no/such/folder")); }

static void run(void (*what)(void)) {
    int status;
    fflush(NULL);
    const pid_t child = fork();
    if (!child) { what(); _exit(0); }
    CHECK(child > 0 && waitpid(child, &status, 0) == child && status == 0);
}
int main(int argc, char **argv) {
    (void)argc;
    snprintf(root, sizeof root, "%s/save", argv[1]);
    CHECK(!mkdir(root, 0777) && !mkdir(at("sub"), 0777));
    write_disk("a.save", "one"), write_disk("sub/b.save", "two");
    run(first);
    disk("a.save", "three"), disk("b", "old"), disk("c", "on"), disk("deep/er/file", "in"), disk(".pending", NULL);
    CHECK(access(at("sub"), F_OK));
    run(second);
    for (int i = 0; i < 5; i++) {
        write_disk("b", "old");
        run(killed), run(after_killed);
    }
    write_disk(".pending", "half of somethi");
    run(damaged);
    run(busy), run(after_busy);
    run(missing);
    puts("save_mem: ok");
    return 0;
}
