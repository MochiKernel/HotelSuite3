#include "trophies.h"
#include "log.h"
#include "save_mem.h"
#include "settings_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The trophies that are not only a number to reach */
enum { ENDING = 23, ALL = LM3_TROPHIES };
static const char *const names[LM3_TROPHIES] = {
    "Suction Ready", "Professor Check-In", "Gooey Reflection",                                              /* 1 to 3 */
    "Boiler Room Access", "Mezzanine Access", "Shopping Spree", "Stage Pass", "Castle Gates",               /* 4 to 17: a floor each */
    "Green Thumb", "Lights, Camera", "Museum Ticket", "Desert Heat", "Now You See It", "Pirate Waters",
    "Gym Membership", "On the Guest List", "The Top Floor",
    "Going Up", "Full Panel", "One Toad Safe", "Toad Trio", "Lost and Found", "Checkout",                                 /* 18 to 23 */
    "Shiny!", "Pocketful of Gems", "Gem Collector", "Gem Expert", "Every Last Gem", "Floor Swept Clean",    /* 24 to 29 */
    "Peek-a-Boo", "Boo Hunter", "No Boo Left Behind",                                                       /* 30 to 32 */
    "Ghost Catcher", "Ghost Wrangler", "Ghost Legend", "Small Fry", "Mini Menace", "Pest Control",          /* 33 to 38 */
    "Six Pack", "Hammer Time", "Seven Slams", "Ghost Bowling", "Elevator Music",                            /* 39 to 43 */
    "Coin Counter", "Pearl Diver",                                                                          /* 44 and 45 */
    "That's a Wrap", "Beach Party", "Moonshot", "Vault Breaker",                                            /* 46 to 49 */
    "Five-Star Guest"};
const char *lm3_trophy_name(int i) { return i >= 0 && i < LM3_TROPHIES ? names[i] : ""; }

/* profile.save of version 1.4.0: a head, then the profile's fields without gaps. The game makes the version number of each part
   from the name and the size of all its fields (main 79e5950f + 0x7996e4), which is where this order comes from. */
#define SIZE 3810
#define PROFILE 0x23f
enum { POLTERGUST = 0xc, EGADD = 0xe, GOOIGI = 0xf, TOADS = 0x19, BRIEFCASE = 0x1c, BOOS = 0x47, GEMS = 0x57, COUNTS = 0xbd, BUTTONS = 0x450 };
/* The game's own counters for its achievements. It has 54 and saves 53: that for haunted objects is not there. */
enum { COINS = 0, PEARLS = 3, RIDES = 23, DIRECTOR = 31, BEACH_BALL = 34, MOON = 36, VAULT = 38, PESTS = 40, GHOSTS, MINI_GHOSTS, HAMMER, SIX_AT_ONCE,
       SEVEN_SLAMS, INTO_ANOTHER };

static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

uint64_t lm3_trophies_of(const void *file, size_t size) {
    const uint8_t *f = file, *p = f + PROFILE;
    uint64_t got = 0;
    if (size != SIZE || u32(f + 4) != SIZE - 8 || u32(f + 0xc) != 0x6f082dda || u32(p + 4) != 0x80cf7434) return 0;
#define GOT(number, condition) if (condition) got |= 1ull << ((number) - 1)
#define COUNT(i) u32(p + COUNTS + (i) * 4)
    GOT(1, p[POLTERGUST]);
    GOT(2, p[EGADD]);
    GOT(3, p[GOOIGI]);
    /* the elevator's buttons: B2, B1, 1F, 2F ... 15F. B1, 1F and 5F come at the start */
    int buttons = 0, number = 4, gems = 0, swept = 0, boos = 0;
    for (int i = 0; i < 17; i++) {
        buttons += p[BUTTONS + i] != 0;
        if (i == 1 || i == 2 || i == 6) continue;
        GOT(number, p[BUTTONS + i]);
        number++;
    }
    GOT(18, buttons >= 9);
    GOT(19, buttons == 17);
    const int toads = (p[TOADS] != 0) + (p[TOADS + 1] != 0) + (p[TOADS + 2] != 0);
    GOT(20, toads >= 1);
    GOT(21, toads == 3);
    GOT(22, p[BRIEFCASE]);
    /* six gems a floor, and the Boos: 2 is collected, 1 only shown on the map */
    for (int i = 0; i < 17; i++) {
        int here = 0;
        for (int k = 0; k < 6; k++) here += p[GEMS + i * 6 + k] == 2;
        gems += here;
        swept |= here == 6;
    }
    for (int i = 0; i < 16; i++) boos += p[BOOS + i] == 2;
    GOT(24, gems >= 1);
    GOT(25, gems >= 10);
    GOT(26, gems >= 25);
    GOT(27, gems >= 50);
    GOT(28, gems >= 102);
    GOT(29, swept);
    GOT(30, boos >= 1);
    GOT(31, boos >= 8);
    GOT(32, boos >= 16);
    GOT(33, COUNT(GHOSTS) >= 100);
    GOT(34, COUNT(GHOSTS) >= 500);
    GOT(35, COUNT(GHOSTS) >= 999);
    GOT(36, COUNT(MINI_GHOSTS) >= 100);
    GOT(37, COUNT(MINI_GHOSTS) >= 500);
    GOT(38, COUNT(PESTS) >= 500);
    GOT(39, COUNT(SIX_AT_ONCE));
    GOT(40, COUNT(HAMMER));
    GOT(41, COUNT(SEVEN_SLAMS));
    GOT(42, COUNT(INTO_ANOTHER));
    GOT(43, COUNT(RIDES) >= 50);
    GOT(44, COUNT(COINS) >= 10000);
    GOT(45, COUNT(PEARLS) >= 150);
    GOT(46, COUNT(DIRECTOR));
    GOT(47, COUNT(BEACH_BALL));
    GOT(48, COUNT(MOON));
    GOT(49, COUNT(VAULT));
#undef COUNT
#undef GOT
    return got;
}

static char path[300];
static void (*show)(const char *);
static uint64_t unlocked, waiting;      /* waiting: unlocked, and not shown yet */
static int listed;                      /* the list was there, or has been made */
static volatile int credits;

static void store(void) {
    char text[LM3_TROPHIES * 40];
    size_t n = 0;
    text[0] = 0;
    for (int i = 0; i < LM3_TROPHIES; i++) if (unlocked >> i & 1) n += (size_t)snprintf(text + n, sizeof text - n, "%d %s\n", i + 1, names[i]);
    lm3_settings_save(path, text, n);
}
void lm3_trophies_start(const char *list, void (*tell)(const char *)) {
    char line[100];
    snprintf(path, sizeof path, "%s", list);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        const int n = atoi(line);
        if (n >= 1 && n <= LM3_TROPHIES) unlocked |= 1ull << (n - 1);
    }
    if (f) fclose(f), listed = 1;
    show = tell;
}
void lm3_trophies_credits(void) { credits = 1; }

void lm3_trophies_tick(void) {
    static const char *const profiles[] = {"LM1Aprofile.save", "LM1Bprofile.save", "LM2Aprofile.save", "LM2Bprofile.save", "LM3Aprofile.save", "LM3Bprofile.save"};
    static unsigned seen, seconds;
    static uint64_t got;
    char text[120];
    if (!show) return;
    if (waiting) {      /* one every three seconds, so that each can be read */
        if (seconds++ % 3) return;
        int i = 0;
        while (!(waiting >> i & 1)) i++;
        waiting &= waiting - 1;
        snprintf(text, sizeof text, "Trophy unlocked: %s", names[i]);
        show(text);
        return;
    }
    seconds = 0;
    const unsigned number = lm3_save_number();
    if (!number || (number == seen && !credits)) return;
    if (number != seen) {
        static uint8_t data[SIZE + 1];
        for (size_t i = 0; i < sizeof profiles / sizeof *profiles; i++) got |= lm3_trophies_of(data, lm3_save_committed(profiles[i], data, sizeof data));
        seen = number;
    }
    if (credits && got >> 18 & 1) got |= 1ull << (ENDING - 1);      /* no end without all buttons of the elevator */
    credits = 0;
    const uint64_t others = (1ull << (ALL - 1)) - 1;
    if (((unlocked | got) & others) == others) got |= 1ull << (ALL - 1);
    const uint64_t fresh = got & ~unlocked;
    if (listed && !fresh) return;
    unlocked |= fresh;
    store();
    const int all = __builtin_popcountll(unlocked), more = __builtin_popcountll(fresh);
    lm3_log("trophies: %d of %d, %d new", all, LM3_TROPHIES, more);
    if (listed && more <= 5) { waiting = fresh; return; }
    /* the first start, or somebody else's save: what is achieved already is not shown one by one */
    if (all || listed) snprintf(text, sizeof text, "HotelSuite3 trophies: %d of %d unlocked", all, LM3_TROPHIES), show(text);
    listed = 1;
}
