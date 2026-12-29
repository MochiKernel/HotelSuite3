#ifndef LM3_TROPHIES_H
#define LM3_TROPHIES_H
#include <stddef.h>
#include <stdint.h>

/* Our own trophies, listed in TROPHY.md: a notification of the console for each, not PlayStation trophies.
   They go by the save data the game has committed (save_mem.c), so the game's code is not touched. */
#define LM3_TROPHIES 50

/* What a profile.save has achieved: bit n is trophy n + 1. 0 for a file that is not one of version 1.4.0. */
uint64_t lm3_trophies_of(const void *profile, size_t size);
const char *lm3_trophy_name(int i);

/* `list`: the file with those that are unlocked. `tell` shows a text on the console's screen. */
void lm3_trophies_start(const char *list, void (*tell)(const char *text));
/* Each second, always from the same thread (the log's). */
void lm3_trophies_tick(void);
/* The game has opened its credits. Any thread. */
void lm3_trophies_credits(void);
#endif
