/* The game's side of trace.c and pad_map.c, in place of Hotel Luigi's presence.c (Discord): lm3_imports.c calls
   lm3_presence_tick on the game's main thread at each pad read of player 1. The addresses are of main 79e5950f (1.4.0) and
   come from presence.c, which explains them. */
#include <windows.h>
#include <stdlib.h>
#include "runtime.h"
#include "hostrt.h"
#include "cache_writer.h"
#include "settings_file.h"
#include "save_mem.h"
#include "cheats.h"
#include "log.h"
#include "trophies.h"
#include "trace.h"

extern void (*plat_exit_hook)(int code);   /* plat_posix.c */
int lm3_in_play;                           /* for lm3_pad_map: GameplayState is on top, so no menu is open */

#define G(off) (GUEST_BASE + (uint64_t)(off))
static uint64_t r64(uint64_t a) { return a ? *(uint64_t *)(uintptr_t)a : 0; }
static uint32_t r32(uint64_t a) { return a ? *(uint32_t *)(uintptr_t)a : 0; }
static uint64_t gcall(Ctx *c, uint64_t fn, uint64_t a0) {
    Ctx keep = *c;
    c->x[0] = a0;
    call_guest(c, fn);
    const uint64_t r = c->x[0];
    *c = keep;
    return r;
}

static void (*watch_pad)(void);
static void each_second(void) {
    static int n;
    watch_pad();
    lm3_trophies_tick();
    if (++n % 10 == 0) lm3_cost_report();
}
static void finish(int code) {
    if (lm3_save_drain(8000)) lm3_log("THE LAST SAVE IS NOT ON THE DISK");
    if (lm3_settings_drain(3000)) lm3_log("the settings are not written");
    const size_t left = lm3_cache_drain(5000);
    if (left) lm3_log("%zu pieces of the shader cache are not written", left);
    lm3_cost_report();
    lm3_log_finish(code);
}

/* First thing in Affogato's own main() (scripts/affogato_patch.py, boot.c); main_ps5.c has opened the log. */
void lm3_start(void) {
    setenv("AG_VK_MISSING", "warn", 0);   /* what the renderer lacks besides shaders is left out too, not the end */
    plat_exit_hook = finish;
    lm3_trace_start();
    watch_pad = lm3_log_each_second;
    lm3_log_each_second = each_second;
}

void lm3_presence_tick(Ctx *c) {
    static uint64_t next;
    lm3_trace_alive();
    const uint64_t states = r64(G(0x1cea920)), n = r32(states);
    lm3_in_play = n && r64(r64(states + 8) + (n - 1) * 8) == r64(G(0x1c69280));
    if (lm3_in_play) lm3_cheats_tick();

    const uint64_t now = GetTickCount64();
    if (now < next) return;
    next = now + 250;
    /* the floor goes by Luigi's object, and the game's function does not ask whether there is one. Before a level runs the
       pointer to it is already set and leads nowhere, so ask only when presence.c does: GameplayState, a room, a profile.
       In a menu the last floor stays. */
    if (!lm3_in_play || !r64(G(0x1c68a90)) || !r64(G(0x19d0940))) return;
    const uint64_t luigi = r64(G(0x1bd2cd8));
    const uint64_t object = luigi ? r64(G(0x18868e0) + (gcall(c, G(0x356e90), luigi) & 0x1ffff) * 8) : 0;
    const int floor = object >> 32 && r64(object + 0xc8) ? (int)gcall(c, G(0x8a1c0), 0) : LM3_NO_FLOOR;
    if (lm3_trace_floor(floor)) lm3_trace_stack("main thread", c->fn, c->x[30], c->x[29], c->x[31]);
}
