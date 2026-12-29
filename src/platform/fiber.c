/* Fibers: stacks that a thread changes between by itself.

   The C library's swapcontext makes a system call for the signal mask at every change. All a change has to keep is what a
   function may expect to find again after a call: on x86-64 rbx, rbp, r12 to r15, the stack pointer, and how the two
   floating-point units round (the game sets that). The rest the compiler has saved already around the call. */
#include "fiber.h"
#include <stdint.h>
#include <stdlib.h>

struct lm3_fiber { void *stack_pointer; };

#ifdef __x86_64__
void lm3_fiber_swap(void **save, void *load) __asm__("lm3_fiber_swap");
void lm3_fiber_begin(void) __asm__("lm3_fiber_begin");
__asm__(".text\n"
        ".globl lm3_fiber_swap\n.p2align 4\nlm3_fiber_swap:\n"
        "  pushq %rbp\n  pushq %rbx\n  pushq %r12\n  pushq %r13\n  pushq %r14\n  pushq %r15\n"
        "  subq $8, %rsp\n  stmxcsr (%rsp)\n  fnstcw 4(%rsp)\n"
        "  movq %rsp, (%rdi)\n"             /* this stack is left here ... */
        "  movq %rsi, %rsp\n"               /* ... and the other one goes on where it was left, by the same function */
        "  ldmxcsr (%rsp)\n  fldcw 4(%rsp)\n  addq $8, %rsp\n"
        "  popq %r15\n  popq %r14\n  popq %r13\n  popq %r12\n  popq %rbx\n  popq %rbp\n"
        "  ret\n"
        ".globl lm3_fiber_begin\n.p2align 4\nlm3_fiber_begin:\n"
        "  movq %rbx, %rdi\n"               /* arg */
        "  callq *%r12\n"                   /* run */
        "  ud2\n");

lm3_fiber *lm3_fiber_of_thread(void) { return calloc(1, sizeof(lm3_fiber)); }

lm3_fiber *lm3_fiber_new(void *stack, size_t size, void (*run)(void *), void *arg) {
    lm3_fiber *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    /* what lm3_fiber_swap takes off, from the lowest address: control words, r15, r14, r13, r12, rbx, rbp, where to return */
    uint64_t *top = (uint64_t *)(((uintptr_t)stack + size) & ~(uintptr_t)15), *s = top - 10;
    uint32_t control[2] = {0, 0};
    __asm__("stmxcsr %0\n fnstcw %1" : "=m"(control[0]), "=m"(*(uint16_t *)&control[1]));
    s[0] = control[0] | (uint64_t)control[1] << 32;
    s[1] = s[2] = s[3] = 0;
    s[4] = (uint64_t)(uintptr_t)run;
    s[5] = (uint64_t)(uintptr_t)arg;
    s[6] = 0;                               /* rbp: a stack walk ends here */
    s[7] = (uint64_t)(uintptr_t)lm3_fiber_begin;
    s[8] = s[9] = 0;                        /* rsp is at s[8] after the return: 16-byte aligned, as before a call */
    f->stack_pointer = s;
    return f;
}
void lm3_fiber_switch(lm3_fiber *from, lm3_fiber *to) { lm3_fiber_swap(&from->stack_pointer, to->stack_pointer); }
void lm3_fiber_free(lm3_fiber *fiber) { free(fiber); }
#endif
