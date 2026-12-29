/* From the GPU's machine code to the driver's SPIR-V, as the renderer does it while the game runs: Affogato's translator,
   its shim and glslang, here built for the Mac. The machine code is written by hand below; nothing is from a game. */
#include "check.h"
#include "shader_fallback.h"
#include "mx_translate.h"
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>
#undef fopen     /* plat_posix.c's, for Windows paths */

int ag_glsl_to_spirv(int stage, const char *glsl, uint32_t **words, size_t *count, char *log, size_t room);
void ag_spirv_free(uint32_t *words);

/* plat_posix.c's, which needs the console */
BOOL InitOnceExecuteOnce(INIT_ONCE *once, BOOL (*fn)(INIT_ONCE *, PVOID, PVOID *), PVOID param, PVOID *ctx) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    if (!once->done) once->done = fn(once, param, ctx);
    pthread_mutex_unlock(&lock);
    return once->done;
}

static void compile(int stage, const char *glsl, const char *save) {
    uint32_t *words = NULL;
    size_t count = 0;
    char log[2000] = "";
    if (!ag_glsl_to_spirv(stage, glsl, &words, &count, log, sizeof log)) fprintf(stderr, "%s\n%s\n", log, glsl), exit(1);
    CHECK(count > 20 && words[0] == 0x07230203);
    if (save) {      /* build.sh gives these to spirv-val when it is installed */
        FILE *f = fopen(save, "wb");
        CHECK(f && fwrite(words, 4, count, f) == count);
        fclose(f);
    }
    ag_spirv_free(words);
}

/* a fragment stage: R0 = min(R1, R2), then the given one, exit; four colour outputs */
static char *translated(int int_out, uint64_t second) {
    const uint64_t nop = 0x50b0000000000f00ull | 7ull << 16;
    uint64_t w[8] = {0, 0x5c60000000000000ull | 7ull << 16 | 1ull << 8 | 2ull << 20 | 7ull << 39, second, nop,
                     0, 0xe30000000000000full | 7ull << 16, nop, nop};
    uint8_t code[0x50 + sizeof w] = {0};
    const uint32_t outputs = 0xf;
    memcpy(code + 0x48, &outputs, 4);
    memcpy(code + 0x50, w, sizeof w);
    MxIn in;
    MxOut out;
    memset(&in, 0, sizeof in), memset(&out, 0, sizeof out);
    in.stage = MX_FRAGMENT, in.code = code, in.code_len = sizeof code, in.target = 1, in.int_out = int_out;
    if (mx_translate(&in, &out)) return out.glsl;
    CHECK(out.why[0]);          /* what shader_miss.log says */
    free(out.glsl);
    return NULL;
}
static const uint64_t add = 0x5c58000000000000ull | 7ull << 16 | 5 | 1ull << 8 | 2ull << 20 | 1ull << 50;      /* R5 = saturate(R1 + R2) */

/* the renderer has several threads that compile, and each may be the first */
static void *worker(void *arg) {
    for (int i = 0; i < 20; i++) {
        char glsl[1536];
        CHECK(lm3_fallback_glsl(glsl, sizeof glsl, (uint32_t)(uintptr_t)arg * 37 + (uint32_t)i));
        compile(1, glsl, NULL);
    }
    return NULL;
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    char path[600], glsl[1536], log[200] = "";
    pthread_t threads[8];
    for (size_t i = 0; i < 8; i++) CHECK(!pthread_create(&threads[i], NULL, worker, (void *)i));
    for (size_t i = 0; i < 8; i++) CHECK(!pthread_join(threads[i], NULL));

    for (int i = 0; i < 2; i++) {
        char *t = translated(i, add);
        CHECK(t);
        snprintf(path, sizeof path, "%s/translated%d.spv", argv[1], i);
        compile(1, t, path);
        free(t);
    }
    CHECK(!translated(0, 0));                                   /* no such instruction */

    CHECK(lm3_fallback_glsl(glsl, sizeof glsl, 0x0206));        /* what is drawn in its place */
    snprintf(path, sizeof path, "%s/stand_in.spv", argv[1]);
    compile(1, glsl, path);
    snprintf(path, sizeof path, "%s/vertex.spv", argv[1]);
    compile(0, "#version 460\nlayout(location = 0) in vec4 p;\nlayout(set = 0, binding = 0) uniform B { mat4 m; };\nvoid main() { gl_Position = m * p; }\n", path);
    snprintf(path, sizeof path, "%s/compute.spv", argv[1]);
    compile(5, "#version 460\nlayout(local_size_x = 8) in;\nlayout(std430, binding = 0) buffer B { uint n[]; };\nvoid main() { atomicAdd(n[gl_LocalInvocationIndex], 1); }\n", path);

    uint32_t *words = NULL;
    size_t count = 0;
    CHECK(!ag_glsl_to_spirv(1, "#version 460\nvoid main() { nothing(); }\n", &words, &count, log, sizeof log));
    CHECK(!words && strstr(log, "nothing"));
    CHECK(!ag_glsl_to_spirv(9, "", &words, &count, log, sizeof log));
    puts("shader ok");
}
