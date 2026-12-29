/* The game's data out of a .nup. See nup.c. */
#ifndef LM3_NUP_H
#define LM3_NUP_H
#include <stddef.h>
#include <stdint.h>

/* The folder with the game's data: `ready` when it exists, else `out`, unpacked there first from the .nup in `folder`
   when that has not been done. NULL when there is neither, or it failed: `why` then says so in words for the player.
   progress: percent done, now and then, from one thread at a time. */
const char *lm3_nup_romfs(const char *ready, const char *folder, const char *out, void (*progress)(int), char *why, size_t room);
/* The same for a pack of add-on content, 1 or 2. The .nup may be another one than the game's. NULL with an empty `why`: there is
   no such pack. */
const char *lm3_nup_dlc(int pack, const char *ready, const char *folder, const char *out, void (*progress)(int), char *why, size_t room);

#endif
