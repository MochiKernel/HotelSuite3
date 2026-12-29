/* What happens to a shader that cannot be used. See shader_fallback.c. */
#ifndef LM3_SHADER_FALLBACK_H
#define LM3_SHADER_FALLBACK_H
#include <stddef.h>
#include <stdint.h>

/* A stage that could not be translated or compiled: one line in shader_miss.log the first time its code is met.
   stage: Affogato's MX_* number; hash: of the shader's machine code; stand_in: a replacement is drawn with. */
void lm3_shader_miss(int stage, uint64_t hash, int program, const char *why, int stand_in);
/* The GLSL of a plain fragment stage: every colour target gets the middle of its range. int_targets: Affogato's
   SSrc.iout (bits 0-7 the targets of an integer format, bits 8-15 the signed ones). 0 when it does not fit. */
int lm3_fallback_glsl(char *out, size_t size, uint32_t int_targets);
/* A draw or a dispatch was left out. The count so far goes into log.txt with each change of floor (trace.c). */
void lm3_draw_left_out(void);
unsigned long long lm3_draws_left_out(void);

#endif
