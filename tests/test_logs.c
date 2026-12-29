/* The three modules together: a shader miss, a change of floor, and what printf writes, in the files. */
#include "check.h"
#include "log.h"
#include "shader_fallback.h"
#include "trace.h"
#include <string.h>
#include <unistd.h>

static char text[1 << 20];
static const char *file(const char *dir, const char *name) {
    char path[600];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    return text;
}
static int count(const char *in, const char *what) {
    int n = 0;
    while ((in = strstr(in, what))) n++, in++;
    return n;
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    char dir[512], glsl[1536];
    snprintf(dir, sizeof dir, "%s/logs", argv[1]);
    CHECK(!lm3_log_start(dir));
    lm3_trace_start();

    /* the stand-in stage: outputs of the targets' own types, and never a cut text */
    CHECK(lm3_fallback_glsl(glsl, sizeof glsl, 0x0206));
    CHECK(strstr(glsl, "out vec4 o0;") && strstr(glsl, "out ivec4 o1;") && strstr(glsl, "out uvec4 o2;") && strstr(glsl, "out vec4 o7;"));
    CHECK(!lm3_fallback_glsl(glsl, 100, 0));
    CHECK(lm3_fallback_glsl(glsl, sizeof glsl, 0xffff));
    snprintf(dir, sizeof dir, "%s/stand_in.frag", argv[1]);
    CHECK(lm3_fallback_glsl(glsl, sizeof glsl, 0x0206));
    FILE *f = fopen(dir, "wb");
    CHECK(f);
    fputs(glsl, f);
    fclose(f);
    snprintf(dir, sizeof dir, "%s/logs", argv[1]);

    printf("a line of the runtime's own\n");
    lm3_trace_import(1, "_ZN2nn2fs8ReadFileENS0_10FileHandleElPvm", 1, 2, 0x7100001234);
    lm3_trace_import(2, "_ZN2nn2os9LockMutexEPNS0_9MutexTypeE", 1, 2, 0x7100001238);
    CHECK(lm3_trace_floor(2) && !lm3_trace_floor(2));
    lm3_trace_import(3, "_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", 3, 4, 0x710000abcd);

    /* two frames, then one that points down: the walk ends there */
    uint64_t stack[8] = {0};
    stack[0] = (uint64_t)(uintptr_t)&stack[4], stack[1] = 0x7100001111, stack[4] = 8, stack[5] = 0x7100002222;
    lm3_trace_stack("test", 0x7100000100, 0x7100000200, (uint64_t)(uintptr_t)&stack[0], (uint64_t)(uintptr_t)&stack[0]);

    lm3_shader_miss(1, 0xabcdef0123456789, 7, "SUATOM: not known", 1);
    lm3_shader_miss(1, 0xabcdef0123456789, 7, "SUATOM: not known", 1);
    lm3_shader_miss(5, 0xabcdef0123456789, 8, "", 0);
    lm3_draw_left_out();
    CHECK(lm3_trace_floor(99) && lm3_floor() == LM3_NO_FLOOR);
    lm3_log_finish(0);

    file(dir, "shader_miss.log");
    CHECK(count(text, "abcdef0123456789 fragment program #7 floor 1F: stand-in (left out where blended): SUATOM: not known") == 1);
    CHECK(count(text, "abcdef0123456789 compute program #8 floor 1F: left out: not compiled") == 1 && count(text, "\n") == 2);
    file(dir, "log.txt");
    CHECK(strstr(text, "a line of the runtime's own"));
    CHECK(strstr(text, "floor none -> 1F, 0 draws left out so far") && strstr(text, "floor 1F -> none, 1 draws left out so far"));
    CHECK(strstr(text, "ms ago _ZN2nn2fs8ReadFile") && strstr(text, "call: t1 _ZN2nn2fs8OpenFile") && !strstr(text, "LockMutex"));
    CHECK(strstr(text, "stack:   #1 0x7100002222") && !strstr(text, "stack:   #2"));
    CHECK(strstr(text, "the program ends with code 0"));

    /* a second start keeps the first session's logs */
    CHECK(!lm3_log_start(dir));
    CHECK(strstr(file(dir, "log.prev.txt"), "the program ends with code 0"));
    CHECK(strstr(file(dir, "shader_miss.prev.log"), "SUATOM"));
    write(1, "logs: ok\n", 9);   /* stdout is the log now */
    _exit(0);                    /* the log's threads still run */
}
