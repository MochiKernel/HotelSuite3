/* What Affogato calls and neither the console's C library nor ps5-kit has. */
#include <ctype.h>
#include <fnmatch.h>
#include <string.h>
#include <sys/types.h>

/* * and ?, which is all that a Windows file pattern has */
int fnmatch(const char *pattern, const char *name, int flags) {
    for (; *pattern; pattern++, name++) {
        if (*pattern == '*') {
            while (*pattern == '*') pattern++;
            if (!*pattern) return 0;
            for (; *name; name++) if (!fnmatch(pattern, name, flags)) return 0;
            return FNM_NOMATCH;
        }
        const int a = (unsigned char)*pattern, b = (unsigned char)*name;
        if (!b || (a != '?' && a != b && !(flags & FNM_CASEFOLD && tolower(a) == tolower(b)))) return FNM_NOMATCH;
    }
    return *name ? FNM_NOMATCH : 0;
}

char *strsignal(int sig) {
    static char *const names[] = {[4] = "illegal instruction", [5] = "trap", [6] = "abort", [8] = "arithmetic fault", [10] = "bus error", [11] = "bad memory access"};
    return sig > 0 && sig < (int)(sizeof names / sizeof *names) && names[sig] ? names[sig] : "signal";
}

int posix_fadvise(int file, off_t from, off_t size, int advice) { (void)file, (void)from, (void)size, (void)advice; return 0; }

/* FFmpeg's log asks whether it may use colours */
int isatty(int file) { (void)file; return 0; }

/* libc++'s file functions ask it for the longest path */
long pathconf(const char *path, int name) { (void)path, (void)name; return 1024; }

/* OpenGL 1 functions that nvn_gl.c, the renderer that is not used here, calls by name. The others it asks the driver for. */
void glPointSize(float size) { (void)size; }
void glPolygonMode(unsigned face, unsigned mode) { (void)face, (void)mode; }
void glTexSubImage1D(unsigned target, int level, int x, int width, unsigned format, unsigned type, const void *pixels) {
    (void)target, (void)level, (void)x, (void)width, (void)format, (void)type, (void)pixels;
}
