/* The trophies: a made-up profile, the first start, new ones after a commit, a second start, the credits.
   test_trophies <folder> [profile.save...]: also prints what real saves have. */
#include "trophies.h"
#include "save_mem.h"
#include "settings_file.h"
#include "log.h"
#include "check.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static uint8_t profile[3810];
static char root[400], list[400], shown[4000];
static int popups;
static void tell(const char *text) { popups++, strcat(shown, text), strcat(shown, "\n"); }
#define BIT(n) (1ull << ((n) - 1))
static void put32(size_t at, uint32_t v) { for (int i = 0; i < 4; i++) profile[at + (size_t)i] = (uint8_t)(v >> i * 8); }
static void count(int i, uint32_t v) { put32(0x23f + 0xbd + (size_t)i * 4, v); }
static void empty(void) {
    memset(profile, 0, sizeof profile);
    put32(4, 3802), put32(0xc, 0x6f082dda), put32(0x23f + 4, 0x80cf7434);
}
static uint64_t of(void) { return lm3_trophies_of(profile, sizeof profile); }
static void commit(void) {
    if (lm3_save_type("LM2Aprofile.save") == LM3_SAVE_NONE) CHECK(lm3_save_create("LM2Aprofile.save", 0, 0));
    struct lm3_save_file *f = lm3_save_open("LM2Aprofile.save", 6);
    CHECK(f && lm3_save_write(f, 0, profile, sizeof profile));
    lm3_save_close(f);
    CHECK(!lm3_save_commit());
}
static void ticks(int n) { while (n--) lm3_trophies_tick(); }

static void rules(void) {
    empty();
    CHECK(of() == 0 && !lm3_trophies_of(profile, 3809));
    uint8_t *const p = profile + 0x23f, *const gems = p + 0x57, *const boos = p + 0x47, *const buttons = p + 0x450;
    p[0xc] = 1, CHECK(of() == BIT(1));
    put32(0x23f + 4, 1), CHECK(of() == 0);      /* another version */
    empty();
    buttons[1] = buttons[2] = buttons[6] = 1, CHECK(of() == 0);      /* the start's */
    buttons[0] = 1, CHECK(of() == BIT(4));
    buttons[3] = 1, buttons[16] = 1, CHECK(of() == (BIT(4) | BIT(5) | BIT(17)));
    memset(buttons, 1, 17), CHECK(of() == ((1ull << 16) - 1) << 3);
    empty();
    memset(gems, 1, 102), memset(boos, 1, 16), CHECK(of() == 0);     /* only on the map */
    gems[7] = 2, CHECK(of() == BIT(24));
    memset(gems, 2, 5), CHECK(of() == BIT(24));
    memset(gems, 2, 6), CHECK(of() == (BIT(24) | BIT(29)));
    memset(gems, 2, 102), CHECK(of() == (BIT(24) | BIT(25) | BIT(26) | BIT(27) | BIT(28) | BIT(29)));
    empty(), memset(boos, 2, 8), CHECK(of() == (BIT(30) | BIT(31)));
    empty(), count(41, 99), CHECK(of() == 0);
    count(41, 999), CHECK(of() == (BIT(33) | BIT(34) | BIT(35)));
    empty(), count(23, 50), count(44, 1), CHECK(of() == (BIT(39) | BIT(43)));
    memset(profile + 0x23f + 8, 2, 0x4a3 - 8), CHECK((of() | BIT(23)) == BIT(50) - 1);      /* every other one can be had */
}
static void first(void) {
    lm3_trophies_start(list, tell);
    ticks(5), CHECK(!popups);      /* no save yet */
    CHECK(lm3_save_mount(root));
    ticks(1), CHECK(!popups);      /* a new player: the list is made, empty */
    empty(), profile[0x23f + 0xc] = 1, commit();
    ticks(9), CHECK(popups == 1 && strstr(shown, "Suction Ready"));
    count(41, 500), commit();
    ticks(9), CHECK(popups == 3 && strstr(shown, "Ghost Wrangler"));
    lm3_trophies_credits(), ticks(5), CHECK(popups == 3);      /* too early for the end */
    CHECK(!lm3_settings_drain(5000) && !lm3_save_drain(5000));
}
static void second(void) {
    lm3_trophies_start(list, tell);
    CHECK(lm3_save_mount(root));
    ticks(5), CHECK(!popups);      /* nothing twice */
    memset(profile + 0x23f + 0x450, 1, 17), commit();
    ticks(60), CHECK(popups == 1 && strstr(shown, "19 of 50"));      /* 16 at once are not shown one by one */
    lm3_trophies_credits();
    ticks(5), CHECK(popups == 2 && strstr(shown, "Checkout"));
    CHECK(!lm3_settings_drain(5000) && !lm3_save_drain(5000));
}
static void run(void (*what)(void)) {
    int status;
    fflush(NULL);
    const pid_t child = fork();
    if (!child) { what(); _exit(0); }
    CHECK(child > 0 && waitpid(child, &status, 0) == child && status == 0);
}
int main(int argc, char **argv) {
    snprintf(root, sizeof root, "%s/trophies", argv[1]), snprintf(list, sizeof list, "%s/trophies.txt", argv[1]);
    CHECK(!mkdir(root, 0777));
    for (int i = 0; i < LM3_TROPHIES; i++) CHECK(*lm3_trophy_name(i) && strlen(lm3_trophy_name(i)) < 30);
    rules();
    empty(), profile[0x23f + 0xc] = 1, count(41, 500);
    run(first), run(second);
    for (int i = 2; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        CHECK(f);
        const uint64_t got = lm3_trophies_of(profile, fread(profile, 1, sizeof profile, f));
        fclose(f);
        printf("%s: %d\n", argv[i], __builtin_popcountll(got));
        for (int k = 0; k < LM3_TROPHIES; k++) if (got >> k & 1) printf("  %d %s\n", k + 1, lm3_trophy_name(k));
    }
    puts("trophies: ok");
    return 0;
}
