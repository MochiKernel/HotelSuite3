/* The unpacker of the game's data, with the packages make_nup.py makes. */
#include "check.h"
#include "nup.h"
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int last, calls;
static void progress(int percent) { CHECK(percent > last && percent <= 100); last = percent, calls++; }
static char top[400], in[512], out[512], text[1024], why[300];
static const char *run(const char *kind) {
    snprintf(in, sizeof in, "%s/nup/%s", top, kind);
    snprintf(out, sizeof out, "%s/nup/%s/romfs", top, kind);
    last = calls = 0, why[0] = 0;
    return lm3_nup_romfs("/nowhere/romfs", in, out, progress, why, sizeof why);
}
static long size_of(const char *name) {
    struct stat st;
    snprintf(text, sizeof text, "%s/%s", out, name);
    return stat(text, &st) ? -1 : (long)st.st_size;
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    snprintf(top, sizeof top, "%s", argv[1]);
    CHECK(run("good") == out && last == 100);
    CHECK(size_of("a.txt") == 5 && size_of("empty") == 0 && size_of("Hotel/Maze.data") == 3 << 20 && size_of("Hotel/deep/er/noise.bin") == 80000 * 32);
    CHECK(size_of("Hotel/Maze.data.part") == -1);
    CHECK(run("good") == out && !calls);                        /* done once */

    snprintf(text, sizeof text, "%s.complete", out);            /* cut short: only what is missing is made again */
    CHECK(!unlink(text) && size_of("a.txt") == 5 && !unlink(text));
    CHECK(run("good") == out && last == 100 && size_of("a.txt") == 5);

    CHECK(!run("damaged") && strstr(why, "damaged") && strstr(why, "noise.bin"));
    CHECK(size_of("Hotel/deep/er/noise.bin") == -1 && size_of("Hotel/deep/er/noise.bin.part") == -1);
    CHECK(!run("damaged"));                                     /* not taken for finished */
    CHECK(!run("short") && strstr(why, "not complete"));
    CHECK(!run("none") && strstr(why, "copy your .nup"));
    CHECK(lm3_nup_romfs(top, in, out, progress, why, sizeof why) == top);

    char dlc[600];                                              /* add-on content */
    const char *folders[] = {"good", "dlc", "two"};
    for (int i = 0; i < 3; i++) {
        snprintf(in, sizeof in, "%s/nup/%s", top, folders[i]);
        snprintf(dlc, sizeof dlc, "%s/1", in);
        snprintf(out, sizeof out, "%s", dlc);
        last = calls = 0;
        CHECK(lm3_nup_dlc(1, "/nowhere/1", in, dlc, progress, why, sizeof why) == dlc && last == 100 && !why[0]);
        CHECK(size_of("PM_Game/Floor.data") == 3000 && size_of("a.txt") == -1);
        last = calls = 0;
        CHECK(lm3_nup_dlc(1, "/nowhere/1", in, dlc, progress, why, sizeof why) == dlc && !calls);
        CHECK(!lm3_nup_dlc(2, "/nowhere/2", in, "/nowhere/out", progress, why, sizeof why) && !why[0] == (i < 2));
    }
    CHECK(!run("dlc") && strstr(why, "no version 1.4.0"));      /* a pack and no game */
    CHECK(run("two") == out && !why[0] && size_of("a.txt") == 5);       /* in whatever order the folder lists them */
    puts("nup ok");
}
