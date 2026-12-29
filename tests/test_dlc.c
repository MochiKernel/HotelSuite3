/* What the game is told about its add-on content (src/runtime/dlc_nnfs.h), in Affogato's own file system. */
#include "nnfs.c"
#include "check.h"
#include <sys/stat.h>

/* the rest of the runtime, which these calls do not need */
int g_hitch_ms;
const int game_mod_count = 0, game_mod_patched = 0;
const char *const game_mod_keys[1] = {0}, *const game_mod_names[1] = {0};
const unsigned char game_mod_default[1] = {0};
volatile unsigned char game_mod_on[1];
void trace_printf(const char *format, ...) { (void)format; }

static Ctx ctx;
static uint64_t call(const char *name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    ctx.x[0] = a, ctx.x[1] = b, ctx.x[2] = c, ctx.x[3] = d;
    for (size_t i = 0; i < sizeof fs_imports / sizeof *fs_imports; i++)
        if (!strcmp(fs_imports[i].name, name)) { fs_imports[i].fn(&ctx); return ctx.x[0]; }
    CHECK(!"the function is in the table");
    return 0;
}
#define LIST "_ZN2nn3aoc16ListAddOnContentEPiii"
#define SIZE "_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi"
#define MOUNT "_ZN2nn2fs17MountAddOnContentEPKciPvm"
#define P(x) ((uint64_t)(uintptr_t)(x))

int main(int argc, char **argv) {
    CHECK(argc == 2);
    char one[300], file[320], host[MAX_PATH];
    int32_t list[4] = {0};
    uint64_t size = 0;
    snprintf(one, sizeof one, "%s/pack", argv[1]);
    mkdir(one, 0777);
    snprintf(file, sizeof file, "%s/Floor.data", one);
    fclose(fopen(file, "w"));

    CHECK(!call(LIST, P(list), 0, 4, 0) && !list[0]);
    setenv("LM3_DLC1", "/nowhere", 1);
    setenv("LM3_DLC2", one, 1);                                  /* the second pack alone keeps its number */
    CHECK(call(LIST, P(list), 0, 4, 0) == 1 && list[0] == 2 && !list[1]);
    setenv("LM3_DLC1", one, 1);
    CHECK(call(LIST, P(list), 0, 4, 0) == 2 && list[0] == 1 && list[1] == 2 && !list[2]);
    CHECK(call(LIST, P(list), 1, 4, 0) == 1 && list[0] == 2);
    CHECK(call(LIST, P(list), 0, 1, 0) == 1 && list[0] == 1);
    CHECK(!call(SIZE, P(&size), 1, 0, 0) && size > 0x18 + 0x20);
    CHECK(call(SIZE, P(&size), 3, 0, 0) && call(MOUNT, P("aoc3"), 3, 0, 0));
    CHECK(!call(MOUNT, P("aoc1"), 1, 0, 0) && !call(MOUNT, P("aoc2"), 2, 0, 0));

    Mount *m;
    char rel[MAX_PATH];
    CHECK(!split_path("aoc2:/Floor.data", &m, rel) && view_path(m, rel, host));
    CHECK(!split_path("aoc2:/other.data", &m, rel) && !view_path(m, rel, host));
    CHECK(split_path("aoc3:/Floor.data", &m, rel) == RESULT_NOT_MOUNTED);
    puts("dlc ok");
}
