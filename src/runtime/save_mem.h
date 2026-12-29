#ifndef LM3_SAVE_MEM_H
#define LM3_SAVE_MEM_H
#include <stddef.h>
#include <stdint.h>

/* The save data, in memory while the game runs. On the PS5 every call that makes, writes or renames a file takes about a
   second during play, and one autosave is 10 of them. The game works on memory; what it commits a thread writes.
   All of a commit reaches the disk or nothing of it: first it is written whole to <root>.pending, then its files get their
   places, then <root>.pending goes. One found at a mount is put in place first.
   Names are relative to the root, with '\' or '/' between folders; case does not matter. Any thread. */

/* Reads the folder, or, when it is already in memory, takes back what was not committed. 0: it cannot be read. */
int lm3_save_mount(const char *root);
void lm3_save_unmount(void);
/* 0 done; 1 refused, a file is open for writing; -1 no memory */
int lm3_save_commit(void);
/* Waits until the last commit is safe on the disk, but not longer than this. Returns 0 when it is. */
int lm3_save_drain(int milliseconds);

/* For trophies.c. The number of the last commit, counted from 1 (what the folder had); 0: nothing is loaded. */
unsigned lm3_save_number(void);
/* A file as it was last committed. Returns its size, or 0 when there is none or it does not fit. */
size_t lm3_save_committed(const char *name, void *to, size_t room);

enum { LM3_SAVE_NONE, LM3_SAVE_FILE, LM3_SAVE_FOLDER };
int lm3_save_type(const char *name);                       /* "": the root */
int lm3_save_create(const char *name, size_t size, int folder);      /* 0: no memory; the name must be free */
int lm3_save_delete(const char *name);                     /* a file, or an empty folder; 0: there is none, or it is not empty */
int lm3_save_rename(const char *from, const char *to);     /* a file; 0: it is not there */
/* Entry number i of a folder: its type and its name without the folder's, LM3_SAVE_NONE after the last. */
int lm3_save_list(const char *folder, int i, char name[256], size_t *size);

struct lm3_save_file;
struct lm3_save_file *lm3_save_open(const char *name, int mode);     /* NULL: no such file. mode is the game's: 2 write, 4 grow */
int lm3_save_is(const void *file, int *mode);              /* 1: an open file of ours; mode may be NULL */
void lm3_save_close(struct lm3_save_file *file);
size_t lm3_save_read(struct lm3_save_file *file, uint64_t at, void *to, size_t size);      /* what there was */
int lm3_save_write(struct lm3_save_file *file, uint64_t at, const void *from, size_t size);
int lm3_save_resize(struct lm3_save_file *file, size_t size);
size_t lm3_save_size(struct lm3_save_file *file);
#endif
