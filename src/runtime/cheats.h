#pragma once
int lm3_row_count(void);
const char *lm3_row_name(int i);
int lm3_row_get(int i);
int lm3_row_set(int i, int value);      /* as nnfs.c's mod_switch_mod_set: 1 done, 0 mods.ini not written, 2 its blocks are off */
int lm3_row_shown(const char *key);      /* a row of the settings menu that does something on the PS5 */
void lm3_cheats_tick(void);             /* on the game's main thread, only while a level is played */
