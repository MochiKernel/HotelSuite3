/* What the game was doing around a change of floor. See trace.c. */
#ifndef LM3_TRACE_H
#define LM3_TRACE_H
#include <stdint.h>

enum { LM3_NO_FLOOR = -1 };   /* a loading screen, a cutscene without Luigi, the menus */

void lm3_trace_start(void);
/* Each call of an SDK function by the game (hostrt.c host_import_real). sym: its number, name: its mangled name. */
void lm3_trace_import(int sym, const char *name, uint64_t x0, uint64_t x1, uint64_t from);
/* The game's call stack into log.txt, from its frame chain (x29). Guest addresses are host addresses in Affogato. */
void lm3_trace_stack(const char *what, uint64_t fn, uint64_t lr, uint64_t fp, uint64_t sp);
/* The last calls of every thread into log.txt. */
void lm3_trace_dump(const char *why);

/* From the game's main thread. alive: at every pad read. floor: 0 = B2, 1 = B1, 2 = 1F ... 16 = 15F, or LM3_NO_FLOOR;
   returns 1 when it changed, after the last calls were logged and the live trace was switched on. */
void lm3_trace_alive(void);
int lm3_trace_floor(int floor);
int lm3_floor(void);
const char *lm3_floor_name(int floor);

#endif
