/* Fibers: stacks that a thread changes between by itself. See fiber.c. */
#ifndef LM3_FIBER_H
#define LM3_FIBER_H
#include <stddef.h>

typedef struct lm3_fiber lm3_fiber;
lm3_fiber *lm3_fiber_of_thread(void);                                               /* the thread as a fiber, so that others can come back to it */
lm3_fiber *lm3_fiber_new(void *stack, size_t size, void (*run)(void *), void *arg); /* run never returns */
void lm3_fiber_switch(lm3_fiber *from, lm3_fiber *to);
void lm3_fiber_free(lm3_fiber *fiber);                                              /* the stack stays the caller's */

#endif
