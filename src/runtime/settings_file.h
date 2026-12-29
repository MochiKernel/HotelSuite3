#ifndef LM3_SETTINGS_FILE_H
#define LM3_SETTINGS_FILE_H
#include <stddef.h>

/* Small files the menu changes (graphics.ini, mods.ini). Giving a file its new name takes the PS5 about a second while a
   game runs, so a thread does it and the menu goes on. Any thread; the data is copied. 0: no memory, nothing is saved. */
int lm3_settings_save(const char *path, const char *data, size_t size);
/* What was saved last in this run, with a 0 after it, to be freed by the caller; NULL: nothing was, read the file. */
char *lm3_settings_load(const char *path, size_t *size);
/* Adds to the end of a file, later and in the order of the calls: the renderer's lists of what it made (pipes.bin and others). */
void lm3_append(const char *path, const void *data, size_t size);
/* Waits until all is on the disk, but not longer than this. Returns the files still to write. */
size_t lm3_settings_drain(int milliseconds);
#endif
