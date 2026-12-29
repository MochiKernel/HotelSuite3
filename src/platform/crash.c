/* The first record of a crash, /data/lm3recomp/crash.txt: written with plain system calls before the longer report in
   log.txt (hostrt.c), which needs the log's threads, locks and the unwinder. scripts/where.py names its addresses. */
#include "platform_ps5.h"
#include "log.h"
#include "memory.h"
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <ps5platform/context.h>
#include <ps5platform/klog.h>

extern const char program[] __asm__("__executable_start");
static const char after_code[] = "constants come after the code";

static void line(int file, const char *format, ...) {
    char text[300] = "[lm3recomp] ";
    va_list args;
    va_start(args, format);
    int n = 12 + vsnprintf(text + 12, sizeof text - 13, format, args);
    va_end(args);
    if (n > (int)sizeof text - 2) n = sizeof text - 2;
    text[n++] = '\n', text[n] = 0;
    if (file >= 0) (void)!write(file, text + 12, (size_t)n - 12);
    sceKernelDebugOutText(0, text);
}

void lm3_crash(int sig, siginfo_t *info, void *context) {
    static volatile int once;
    if (__atomic_exchange_n(&once, 1, __ATOMIC_SEQ_CST)) return;
    const mcontext_t *m = &((const ucontext_t *)context)->uc_mcontext;
    const uintptr_t base = (uintptr_t)program, size = (uintptr_t)after_code - base;
    const int file = open(LM3_DATA "/crash.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    line(file, "signal %d, code %d, address %p, error %#lx", sig, info->si_code, info->si_addr, (unsigned long)m->mc_err);
    line(file, "program at %p, its code below +%#zx", (const void *)program, (size_t)size);
    line(file, "at +%#lx (rip %#lx)", (unsigned long)m->mc_rip - base, (unsigned long)m->mc_rip);
    line(file, "rax %#lx rbx %#lx rcx %#lx rdx %#lx rsi %#lx rdi %#lx", (long)m->mc_rax, (long)m->mc_rbx, (long)m->mc_rcx,
         (long)m->mc_rdx, (long)m->mc_rsi, (long)m->mc_rdi);
    line(file, "rbp %#lx rsp %#lx r8 %#lx r9 %#lx r10 %#lx r11 %#lx", (long)m->mc_rbp, (long)m->mc_rsp, (long)m->mc_r8,
         (long)m->mc_r9, (long)m->mc_r10, (long)m->mc_r11);
    line(file, "r12 %#lx r13 %#lx r14 %#lx r15 %#lx", (long)m->mc_r12, (long)m->mc_r13, (long)m->mc_r14, (long)m->mc_r15);
    /* what looks like a return address on the stack: callers, and leftovers. To the end of its first 16 KB page, then one more;
       a fault here ends the record, not the lines above */
    const uintptr_t *word = (const uintptr_t *)((uintptr_t)m->mc_rsp & ~(uintptr_t)7);
    const uintptr_t *const end = (const uintptr_t *)(((uintptr_t)word | 0x3fff) + 1);
    for (int shown = 0; word < end && shown < 60; word++)
        if (*word - base < size) line(file, "stack +%#lx", *word - base), shown++;
    if (file >= 0) close(file);
}
