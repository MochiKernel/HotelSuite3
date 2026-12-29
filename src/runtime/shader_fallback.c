/* Shaders that cannot be translated must not end the game.

   Affogato stops the program at the first draw whose shader it cannot translate or compile (nvn_vk_missing, exit code 7).
   scripts/affogato_patch.py sends those places here instead:

   - fragment stage, opaque draw: drawn with a plain stand-in (lm3_fallback_glsl), so the object keeps its place and depth;
   - fragment stage, blended draw (light cones, Gooigi, fog): left out. Next to nothing is missing from the picture then,
     while a flat colour would cover what is behind it;
   - vertex, geometry or tessellation stage: the draw is left out, since without it there are no positions to draw at;
   - compute stage: the dispatch is left out. Skinning is a compute stage, so a missing one can leave a character in a heap.

   Every such stage is listed once in shader_miss.log with the instruction the translator stopped at. A stage that made the
   GPU driver itself crash is remembered by Affogato between runs (nvn_vk_m4.c, cpf_make) and comes here as "not compiled".
   None of this helps against a shader that hangs the GPU. */
#include "shader_fallback.h"
#include "log.h"
#include "trace.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

enum { SEEN = 4096 };   /* a power of two */
static uint64_t seen[SEEN];
static unsigned nseen;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_ullong left_out;

/* 1 the first time a hash comes, and always once the table is nearly full: a line too many is better than one missing */
static int first_time(uint64_t key) {
    int first = 1;
    if (!key) key = 1;
    pthread_mutex_lock(&lock);
    if (nseen < SEEN - SEEN / 8) {
        unsigned i = (unsigned)(key ^ key >> 32) & (SEEN - 1);
        while (seen[i] && seen[i] != key) i = (i + 1) & (SEEN - 1);
        if (seen[i]) first = 0;
        else seen[i] = key, nseen++;
    }
    pthread_mutex_unlock(&lock);
    return first;
}

void lm3_shader_miss(int stage, uint64_t hash, int program, const char *why, int stand_in) {
    static const char *const names[] = {"vertex", "fragment", "geometry", "tess-control", "tess-evaluation", "compute"};
    if (!first_time(hash * 6 + (unsigned)stage)) return;
    lm3_log_miss("%016llx %s program #%d floor %s: %s: %s", (unsigned long long)hash,
                 stage >= 0 && stage < 6 ? names[stage] : "?", program, lm3_floor_name(lm3_floor()),
                 stand_in ? "stand-in (left out where blended)" : "left out", why && *why ? why : "not compiled");
}

int lm3_fallback_glsl(char *out, size_t size, uint32_t int_targets) {
    size_t n = 0;
    char body[640];
    size_t b = 0;
    int k = snprintf(out, size, "#version 460\n");
    if (k < 0 || (n = (size_t)k) >= size) return 0;
    for (unsigned i = 0; i < 8; i++) {
        const int integer = int_targets >> i & 1, is_signed = int_targets >> (8 + i) & 1;
        k = snprintf(out + n, size - n, "layout(location = %u) out %s o%u;\n", i, !integer ? "vec4" : is_signed ? "ivec4" : "uvec4", i);
        if (k < 0 || (n += (size_t)k) >= size) return 0;
        k = snprintf(body + b, sizeof body - b, integer ? " o%u = %s(0);" : " o%u = %s(0.5, 0.5, 0.5, 1.0);", i,
                     !integer ? "vec4" : is_signed ? "ivec4" : "uvec4");
        if (k < 0 || (b += (size_t)k) >= sizeof body) return 0;
    }
    k = snprintf(out + n, size - n, "void main() {%s }\n", body);
    return k >= 0 && n + (size_t)k < size;
}

void lm3_draw_left_out(void) { atomic_fetch_add_explicit(&left_out, 1, memory_order_relaxed); }
unsigned long long lm3_draws_left_out(void) { return atomic_load_explicit(&left_out, memory_order_relaxed); }
