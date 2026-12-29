/* The console's memory for the game and its threads. See memory.c. */
#ifndef LM3_MEMORY_H
#define LM3_MEMORY_H
#include <signal.h>
#include <stddef.h>
#include <stdint.h>

/* what a new range is for */
enum {
    LM3_BACKED = 1,   /* has memory from the start, zeroed, readable and writable; otherwise only its addresses are taken */
    LM3_WATCHED = 2,  /* with LM3_BACKED: lm3_mem_written tells which 4 KB pages were written */
    LM3_STACK = 4     /* its top has memory, the rest gets it when it is reached; below it is a guard */
};
/* the console's bits, and mmap's */
enum { LM3_NONE = 0, LM3_READ = 1, LM3_WRITE = 2, LM3_RW = 3 };

/* at: exactly there, or NULL; 0: anywhere. 64 KB aligned either way. */
void *lm3_mem_map(uintptr_t at, size_t size, int what);
int lm3_mem_unmap(void *start);                                 /* these return 0, or -1 */
int lm3_mem_commit(uintptr_t at, size_t size, int protection);  /* memory where there is none yet, then the protection */
int lm3_mem_protect(uintptr_t at, size_t size, int protection);
int lm3_mem_drop(uintptr_t at, size_t size);                    /* the memory is given back; reads as zero once committed again */

/* The watch. Returns 0 when [at, at + size) is not in one watched range. Lists the pages written since they were last reset,
   at most `room`, and with `reset` counts those as not written; list NULL: resets all of them. */
int lm3_mem_written(uintptr_t at, size_t size, int reset, void **list, size_t room, size_t *count);
int lm3_mem_is_watched(uintptr_t at, size_t size);
/* Before the kernel writes there (read()): it does not fault on a page of ours, it fails. */
void lm3_mem_touch(uintptr_t at, size_t size);

/* What is at an address, up to *end. Returns 0 nothing, 1 addresses taken without memory, 2 memory with *protection. */
int lm3_mem_query(uintptr_t at, uintptr_t *start, uintptr_t *end, int *protection);

/* Our fault handler in front of the one there is now. Again after someone else has put theirs in front. */
void lm3_mem_catch(void);
/* Called first at a fault that is a crash. */
extern void (*lm3_mem_lost)(int sig, siginfo_t *info, void *context);
/* This thread's stack for signal handlers: one that has no stack left cannot run the handler that gives it more. */
void lm3_mem_signal_stack(void);

/* A thread on a stack of this kind; nobody joins it. 0, or an errno value. */
int lm3_thread_start(void *(*run)(void *), void *arg, size_t stack);

#endif
