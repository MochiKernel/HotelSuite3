/* What Affogato's POSIX code takes from Linux and the console's FreeBSD spells another way. Included before every file. */
#ifndef LM3_PS5_H
#define LM3_PS5_H
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/endian.h>
#undef bswap32              /* macros there, functions in Affogato's runtime.h */
#undef bswap64

#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0                                  /* memory is not counted before it is touched */
#endif
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE (MAP_FIXED | MAP_EXCL)       /* fail when something is at the address already */
#endif

#ifndef O_DSYNC
#define O_DSYNC O_SYNC
#endif

void plat_exit_process(int code) __attribute__((noreturn));
#define exit(code) plat_exit_process(code)       /* the console takes exit() for a crash, and the log has to be finished first */

/* log.c moves stdout to the log by assigning it, which the console's printf, puts and putchar do not look at */
#define printf(...) fprintf(stdout, __VA_ARGS__)
#define puts(text) fprintf(stdout, "%s\n", text)
#define putchar(c) fputc(c, stdout)

int sceKernelGetCurrentCpu(void);
static inline int sched_getcpu(void) { return sceKernelGetCurrentCpu(); }

#endif
