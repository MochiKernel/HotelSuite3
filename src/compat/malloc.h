/* glibc's malloc.h, which Affogato includes: the console's libc has the same functions in these two. */
#include <stdlib.h>
#ifndef __APPLE__          /* the tests */
#include <malloc_np.h>
#endif
