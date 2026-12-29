#!/usr/bin/env python3
"""Changes to Affogato's runtime and Hotel Luigi's game folder, made on copies in the work folder.

    affogato_patch.py <Affogato's runtime> <out> <Hotel Luigi's games/lm3/runtime> <out>

Each text to find must be in its file exactly once, so another version of Affogato stops the build instead of being half patched."""
import os
import re
import shutil
import sys


class CUT(tuple):
    """Everything from the first text up to the second, which stays."""
    def __new__(cls, start, end):
        return super().__new__(cls, (start, end))


MISS = '#include "shader_fallback.h"\n#include "trace.h"\n#include "cache_writer.h"\n#include "settings_file.h"\n'

GAME = {"project.h", "lm3_imports.c"}       # in Hotel Luigi's game folder, the rest in Affogato's runtime
PATCHES = {
    # src/runtime/cheats.c adds its rows to the mods'; a mod is off until it is switched on
    "pcmenu.c": [
        ("int display_clipboard_set(const char *text);\n",
         '#include "cheats.h"\n#define mod_switch_mod_count lm3_row_count\n#define mod_switch_mod_name lm3_row_name\n'
         "#define mod_switch_mod_get lm3_row_get\n#define mod_switch_mod_set lm3_row_set\nint display_clipboard_set(const char *text);\n"),
        ('"Multiplayer", "Mods"};', '"Multiplayer", "Mods & Cheats"};'),
        ('"A code mod from the mods folder. It switches now and works as the game next runs its code (some only after a reload), and stays so at the next start (config/mods.ini)."',
         '"It works at once, some mods only after the next loading. A mod stays on at the next start, a cheat does not. Money stays in your save."'),
        # "PS5 Settings": only the rows that do something here (src/runtime/cheats.c, lm3_row_shown), and no tab without one
        ('"Controller Buttons" : "PC Settings";', '"Controller Buttons" : "PS5 Settings";'),
        ("            g_shown[i] = 1; g_cur[i] = 0;", "            g_shown[i] = lm3_row_shown(r->key); g_cur[i] = 0;"),
        ("g_shown[i] = game_row(r->key) && ", "g_shown[i] = lm3_row_shown(r->key) && game_row(r->key) && "),
        ("static int tab_on(int t) { return t == PG_MODS ? g_mods > 0 : t != PG_MP || GAME_MULTIPLAYER; }",
         "static int tab_on(int t) { for (int i = 0; i < NROW; i++) if (g_shown[i] && k_rows[i].page == t) return 1; return 0; }"),
        ("static void page_go(void) { page_switch(PG_DISPLAY, -1); }", "static void page_go(void) { page_switch(PG_GRAPHICS, -1); }"),
        ("Target frame rate (30 to 960 fps; any integer can be set in graphics.ini). Applies at the next start.", "Applies at the next start."),
        ('"30", "40", "60", "90", "120", "144", "165", "180", "240", "360", "480", "720", "960"', '"30", "60"'),
        ('"30 fps", "40 fps", "60 fps", "90 fps", "120 fps", "144 fps", "165 fps", "180 fps", "240 fps", "360 fps", "480 fps", "720 fps", "960 fps"}, PG_DISPLAY',
         '"30 fps", "60 fps"}, PG_GRAPHICS'),
        CUT('"TAA and FSR 1: built in and light', '"AG_UPSCALER", "off", A_SCALE'),
        ('"AG_UPSCALER", "off", A_SCALE', '"FSR 3 draws the scene smaller and makes it sharp again over several frames: Quality looks best, Performance is lightest. '
         'FSR 1 works on single frames, TAA only smooths edges. Applies when this panel closes.", "AG_UPSCALER", "off", A_SCALE'),
        CUT('"dlaa", "dlss_quality"', '"fsr1", "fsr1_quality"'),
        CUT('"DLAA", "DLSS Quality"', '"FSR 1", "FSR 1 Quality"'),
        ("(FSR 1, FSR 3, DLSS, FSR 4, XeSS or TAA alike)", "(FSR 1, FSR 3 or TAA alike)"),
        # 2.0 is 4K already, the most a PS5 shows
        ('"1.6", "2.0", "2.4", "3.0"},', '"1.6", "2.0"},'),
        (', "2.4 \\xC3\\x97", "3.0 \\xC3\\x97"}, PG_GRAPHICS', '}, PG_GRAPHICS'),
        ("Auto follows your system's display language.", "Auto is English (US)."),
        ('%s / %s: Tab  \\xC2\\xB7  F1 or Start + Select: Close"', '%s / %s: Tab  \\xC2\\xB7  Options + touch pad: Close"'),
    ],
    # the game's own rows, without the rooms with other PCs
    "project.h": [
        (" A floor still ends when its goal is met. In a room with other PCs, the host's setting is the room's.", " A floor still ends when its goal is met."),
        ("Off: with one player on this PC, a ScareScraper trap lets you go at once. Two or more players on this PC, or another PC in the room, keep the traps.",
         "Off: with one player, a ScareScraper trap lets you go at once. Two players keep the traps."),
    ],
    # the menu's settings are written by a thread (src/runtime/settings_file.c)
    "gfx_options.c": [
        ("static char *ini_read_all(const char *path, size_t *len) {\n",
         "#include \"settings_file.h\"\nstatic char *ini_read_all(const char *path, size_t *len) {\n    char *saved = lm3_settings_load(path, len);\n    if (saved) return saved;\n"),
        ("    char *b = ini_read_all(path, &len), tmp[MAX_PATH + 8];\n", "    char *b = ini_read_all(path, &len), *out = NULL;\n"),
        CUT('    snprintf(tmp, sizeof tmp, "%s.tmp", path);\n    FILE *f = fopen(tmp, "wb");\n    if (!f) { free(b); return 0; }', "    if (!done) fprintf(f,"),
        ("    if (!done) fprintf(f,",
         "    size_t lines = 1, n = 0;\n"
         "    for (size_t i = 0; b && i < len; i++) lines += b[i] == '\\n';\n"
         "    if (!(out = malloc(len + lines * vl + strlen(key) + vl + 16))) { free(b); return 0; }\n"
         "#define PUT(p, size) (memcpy(out + n, (p), (size)), n += (size))\n"
         "    for (size_t s = 0; b && s < len; ) {\n        size_t e = s;\n        while (e < len && b[e] != '\\n') e++;\n        if (e < len) e++;\n"
         "        if (ini_line_kv(b + s, e - s, key, &vs, &ve)) { PUT(b + s, vs); PUT(val, vl); PUT(b + s + ve, e - s - ve); done = 1; }\n"
         "        else PUT(b + s, e - s);\n        s = e;\n    }\n#undef PUT\n"
         "    if (!done) n += (size_t)sprintf(out + n,"),
        ("    free(b);\n    if (fclose(f) || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(tmp); printf(",
         "    free(b);\n    const int saved = lm3_settings_save(path, out, n);\n    free(out);\n    if (!saved) { printf("),
    ],
    "nnfsdir.c": [
        ("    int nroots = fs_dir_roots((const char *)(uintptr_t)A1, roots, &result);\n",
         "    char rel[MAX_PATH];\n    const int ours = lm3_save_folder((const char *)(uintptr_t)A1, rel, &result);\n"
         "    int nroots = ours ? 0 : fs_dir_roots((const char *)(uintptr_t)A1, roots, &result);\n"),
        ("    d->magic = DIR_MAGIC;\n",
         "    d->magic = DIR_MAGIC;\n    size_t size;\n    char one[256];\n"
         "    for (int i = 0, type; ours && (type = lm3_save_list(rel, i, one, &size)); i++) {\n"
         "        if (!(mode & (type == LM3_SAVE_FILE ? 2 : 1))) continue;\n"
         "        if (d->count == cap) { cap = cap ? cap * 2 : 32; d->entries = realloc(d->entries, sizeof(HostEntry) * (size_t)cap); }\n"
         "        HostEntry *e = &d->entries[d->count++];\n        memset(e, 0, sizeof *e);\n        strcpy(e->name, one);\n"
         "        e->is_file = type == LM3_SAVE_FILE;\n        e->size = (int64_t)size;\n    }\n"),
        ("static int entry_cmp(const void *a", '#include "save_mem.h"\nint lm3_save_folder(const char *guest, char rel[MAX_PATH], uint32_t *result);      /* save_nnfs.h */\nstatic int entry_cmp(const void *a'),
    ],
    "nnfs.c": [
        # the user's save data is in memory (src/runtime/save_mem.c)
        ("enum { MK_ROM = 1, MK_SAVE, MK_CACHE, ", "enum { MK_ROM = 1, MK_MEM = 9, MK_SAVE = 2, MK_CACHE, "),
        ("    if (kind != MK_ROM) {\n        snprintf(m->work,", "    if (kind != MK_ROM && kind != MK_MEM) {\n        snprintf(m->work,"),
        ('#define FS(n) "_ZN2nn2fs" n\n', '#include "save_nnfs.h"\n#include "dlc_nnfs.h"\n#define FS(n) "_ZN2nn2fs" n\n'),
        ("static const ImportDef fs_imports[] = {\n",
         'static const ImportDef fs_imports[] = {\n    {"_ZN2nn3aoc16ListAddOnContentEPiii", aoc_ListAddOnContent},\n'
         '    {FS("31QueryMountAddOnContentCacheSizeEPmi"), fs_QueryMountAddOnContentCacheSize}, {FS("17MountAddOnContentEPKciPvm"), fs_MountAddOnContent},\n'),
        ("static char *mods_read(const char *path, int *bad) {\n    *bad = 0;\n",
         '#include "settings_file.h"\nstatic char *mods_read(const char *path, int *bad) {\n    *bad = 0;\n    size_t size;\n    char *saved = lm3_settings_load(path, &size);\n    if (saved) return saved;\n'),
        ("    char path[MAX_PATH], tmp[MAX_PATH + 8];\n    mods_ini_path(path);\n    int bad;\n", "    char path[MAX_PATH];\n    mods_ini_path(path);\n    int bad;\n"),
        CUT('    snprintf(tmp, sizeof tmp, "%s.tmp", path);\n    FILE *f = t ?', '        printf("code mod switches: %s = %s NOT written'),
        ('        printf("code mod switches: %s = %s NOT written', '    if (!t || !lm3_settings_save(path, t, strlen(t))) {\n        printf("code mod switches: %s = %s NOT written'),
    ],
    "mods_ini.h": [("part < 2 ? 1 : def", "part < 2 ? part : def")],
    "boot.c": [
        ("    project_env();\n", "    project_env();\n    { void lm3_start(void); lm3_start(); }\n"),
        # main() is src/platform/main_ps5.c's
        ("int main(int argc, char **argv) { return b3_main(argc, argv); }", "int lm3_boot(int argc, char **argv) { return b3_main(argc, argv); }"),
    ],
    # The game is in the same program here, not in a library: it calls the runtime's functions directly.
    "game_shim.c": [
        ('#include "runtime.h"\n', "#undef fn_table\n#undef fn_table_count\n#undef dyn_syms\n#undef dyn_sym_count\n" '#include "runtime.h"\n'),
        CUT("static GameHost host;\n", "#ifdef _WIN32\n"),
        ("    host = *h;\n", "    (void)h;\n"),
        CUT('#if defined(__x86_64__)\n#include "soft_fmaf.h"', "__declspec(dllexport) void game_bind"),     # the console has FMA3
    ],
    # The PS5's memory, threads, fibers and modules are src/platform's; what else is in plat_posix.c does for the PS5 too.
    "plat.h": [
        CUT("#define plat_mprotect mprotect\n", "/* Interlocked*: full barriers"),
        ("/* Interlocked*: full barriers",
         '#include "memory.h"\n'
         "#define plat_mprotect(p, size, prot) lm3_mem_protect((uintptr_t)(p), (size), (prot))\n"
         "#define plat_map_fixed(addr, size) lm3_mem_map((addr), (size), LM3_BACKED)\n"
         "#define plat_alloc(size) lm3_mem_map(0, (size), LM3_BACKED)\n"
         "#define plat_reserve(size) lm3_mem_map(0, (size), 0)\n"
         "#define plat_commit(p, size) (!lm3_mem_commit((uintptr_t)(p), (size), LM3_RW))\n"
         "#define plat_protect(p, size, prot) (!lm3_mem_protect((uintptr_t)(p), (size), (prot) == PLAT_RW ? LM3_RW : (prot) == PLAT_RO ? LM3_READ : LM3_NONE))\n"
         "#endif\n\n/* Interlocked*: full barriers"),
    ],
    "plat_posix.c": [
        ("#include <linux/fs.h>\n#include <linux/userfaultfd.h>\n#include <sys/ioctl.h>\n#include <sys/random.h>\n"
         "#include <sys/syscall.h>\n#include <ucontext.h>\n", "#include <pthread_np.h>\n"),
        CUT("#if !defined(__APPLE__) && !defined(PAGEMAP_SCAN)", "#ifndef __APPLE__\n/* [witchtime] the start of this module"),
        CUT("extern const char __ehdr_start", "static DWORD self_tid(void) { return (DWORD)syscall(SYS_gettid); }"),
        ("static DWORD self_tid(void) { return (DWORD)syscall(SYS_gettid); }", "static DWORD self_tid(void) { return (DWORD)pthread_getthreadid_np(); }"),
        CUT("    pthread_attr_t at;\n", "    pthread_attr_destroy(&at);\n"),
        ("    pthread_attr_destroy(&at);\n", "    int e = lm3_thread_start(thread_entry, h, stack ? stack : (SIZE_T)8 << 20);\n"),
        CUT("/* ---------------------------------------------------------------- fibers */",
            "/* ---------------------------------------------------------------- files: Windows paths (plat_path) */"),
        # the kernel's copy into a page of ours that is not there yet, or watched, does not fault: it fails
        ("#ifdef __APPLE__\n    ww_touch((uintptr_t)buf, n);   /* the kernel's copy into a watched page does not fault: it fails */\n#endif\n",
         "    lm3_mem_touch((uintptr_t)buf, n);\n"),
        CUT("BOOL GetProcessAffinityMask(", "/* __argc / __argv as the MSVC"),
        ("/* __argc / __argv as the MSVC",
         "BOOL GetProcessAffinityMask(HANDLE p, DWORD_PTR *proc, DWORD_PTR *sys) {\n"
         "    SYSTEM_INFO si;\n    (void)p;\n    GetSystemInfo(&si);\n    *proc = *sys = si.dwActiveProcessorMask;\n    return TRUE;\n}\n"
         "BOOLEAN SystemFunction036(PVOID buf, ULONG n) { arc4random_buf(buf, n); return TRUE; }\n"
         "/* __argc / __argv as the MSVC"),
        ("__attribute__((constructor)) static void save_args(int argc, char **argv) { __argc = argc; __argv = argv; }\n", ""),
        CUT("BOOL GetModuleHandleExA(", "HANDLE CreateMutexA("),
        # what takes long on the disk goes into the log
        ("/* ---------------------------------------------------------------- files: Windows paths (plat_path) */\n",
         "/* ---------------------------------------------------------------- files: Windows paths (plat_path) */\n"
         '#include "log.h"\n'
         "static double file_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }\n"
         "static void file_took(double from, const char *what, const char *path, unsigned long long size) {\n"
         "    static volatile LONG lines;\n    const int error = errno;\n    const double ms = file_ms() - from;\n"
         '    if (ms > 80 && InterlockedIncrement(&lines) <= 300) lm3_log("slow file: %s took %.0f ms on thread %u: %s %llu bytes", what, ms, (unsigned)self_tid(), path, size);\n    errno = error;\n}\n'),
        *[(f"BOOL {n}({args}) {{", f"static BOOL {n}_({args});\nBOOL {n}({args}) {{ const double t = file_ms(); const BOOL r = {n}_({call}); file_took(t, \"{n}\", {path}, {size}); return r; }}\nstatic BOOL {n}_({args}) {{")
          for n, args, call, path, size in (
            ("CreateDirectoryA", "LPCSTR path, SECURITY_ATTRIBUTES *sa", "path, sa", "path", "0"),
            ("DeleteFileA", "LPCSTR path", "path", "path", "0"),
            ("MoveFileExA", "LPCSTR from, LPCSTR to, DWORD flags", "from, to, flags", "to", "0"),
            ("ReadFile", "HANDLE h, LPVOID buf, DWORD n, DWORD *got, OVERLAPPED *ov", "h, buf, n, got, ov", '""', "n"),
            ("WriteFile", "HANDLE h, LPCVOID buf, DWORD n, DWORD *put, OVERLAPPED *ov", "h, buf, n, put, ov", '""', "n"),
            ("SetEndOfFile", "HANDLE h", "h", '""', "0"))],
        ("BOOL FlushFileBuffers(HANDLE h) { return fsync(file_fd(h)) == 0; }",
         'BOOL FlushFileBuffers(HANDLE h) { const double t = file_ms(); const BOOL r = fsync(file_fd(h)) == 0; file_took(t, "fsync", "", 0); return r; }'),
        ("    int fd = open(p, o | O_CLOEXEC, 0644);\n", '    const double t_open = file_ms();\n    int fd = open(p, o | O_CLOEXEC, 0644);\n    file_took(t_open, "open", p, 0);\n'),
    ],
    "nvn_vk.c": [
        # the driver is linked in, without the loader: it gives most functions only for an instance, so they are asked for twice
        ("    void *p = (void *)GetProcAddress(V.loader, name);\n    if (!p) {",
         "    extern VkInstance lm3_vulkan;\n    void *p = (void *)GetProcAddress(V.loader, name);\n    if (!p && lm3_vulkan) {"),
        ('    if (r != VK_SUCCESS) vk_fatal("vkCreateInstance", r);\n',
         '    if (r != VK_SUCCESS) vk_fatal("vkCreateInstance", r);\n'
         "    { extern VkInstance lm3_vulkan; lm3_vulkan = V.instance; }\n"
         "#define X(ret, name, args) name = vk_sym(#name);\n    VKF(X)\n#undef X\n"),
    ],
    "hostrt.c": [
        # the console's code can be run and not read, and this looks at the machine code of each handler: a crash at the start
        ("int audit_trivial(ImportFn fn, long long *x0, int *sets_x0) {\n",
         "int audit_trivial(ImportFn fn, long long *x0, int *sets_x0) {\n#ifdef __PROSPERO__\n    (void)fn; *x0 = 0; *sets_x0 = 0;\n    return 0;\n#endif\n"),
        ("static void crash_signal(int sig, siginfo_t *si, void *uc) {\n    (void)uc;\n",
         "void lm3_crash(int sig, siginfo_t *info, void *context);\nstatic void crash_signal(int sig, siginfo_t *si, void *uc) {\n    lm3_crash(sig, si, uc);\n"),
        # src/platform/memory.c's fault handler has to come before the crash report's
        ("    sigaction(SIGSEGV, &sa, NULL);\n}\n#else\n", "    sigaction(SIGSEGV, &sa, NULL);\n    lm3_mem_catch();\n}\n#else\n"),
        # the last SDK calls of each thread (trace.c)
        ("static void host_import_real(Ctx *c, int sym) {\n    static volatile LONG order_count;\n",
         "void lm3_trace_import(int sym, const char *name, uint64_t x0, uint64_t x1, uint64_t from);\n"
         "static void host_import_real(Ctx *c, int sym) {\n    static volatile LONG order_count;\n"
         "    lm3_trace_import(sym, dyn_syms[sym].name, c->x[0], c->x[1], c->x[30] - 4);\n"),
        # FreeBSD's backtrace counts in size_t
        ("    void *pcs[96]; int backtrace(void **, int);\n", "    void *pcs[96]; size_t backtrace(void **, size_t);\n"),
    ],
    "os_threads.c": [
        # the console's mutex does not show its owner; only a diagnostic (AG_HITCH) asks
        ("return key ? (DWORD)(uintptr_t)obj(key)->cs.OwningThread : 0;", "(void)key; return 0;"),
    ],
    "nnmovie_mf.c": [   # src/runtime/webm.c reads the files; ps5-kit's own video player decodes on four threads too
        ("if (cc) cc->thread_count = 0; ", "if (cc) cc->thread_count = 4; "),
    ],
    "nvn_gl.c": [
        ("timespec_get(&ts, TIME_UTC);", "clock_gettime(CLOCK_REALTIME, &ts);"),
    ],
    "nvn_vk_wd.c": [   # as in os_threads.c
        ("    DWORD o = (DWORD)(uintptr_t)cs->OwningThread;\n    if (o) wdp(\"  lock %s: OWNED by thread %lu (%s), recursion %ld, lock count %ld\\n\", "
         "name, (unsigned long)o, wd_tname(o, tb, sizeof tb), (long)cs->RecursionCount, (long)cs->LockCount);\n"
         "    else wdp(\"  lock %s: free\\n\", name);\n",
         "    (void)cs; (void)tb;\n    wdp(\"  lock %s: its owner is not known here\\n\", name);\n"),
    ],
    "nvn_vk_m4.c": [
        ("    uint64_t tbind_hash; int tbind_ok;             /* cached Set-1 binding-number hash for g_tset lookup */\n} VStage;\n",
         "    uint64_t tbind_hash; int tbind_ok;             /* cached Set-1 binding-number hash for g_tset lookup */\n"
         "    int stand_in;                                  /* [lm3recomp] the plain stage in place of one that failed (shader_fallback.c) */\n"
         "} VStage;\n" + MISS),
        ("    int s = v->stage, done = 0;\n", "    int s = v->stage, done = 0;\n    char why[256] = \"\";\n    lm3_cost_begin();\n"),
        ("        in.lone_lane = vk_lone_lane(s);\n", "        in.lone_lane = vk_lone_lane(s);\n        lm3_cost(LM3_LOOK);\n"),
        ("            uint64_t spv_hash = 0;\n            if (src->hdr)", "            uint64_t spv_hash = 0;\n            lm3_cost(LM3_TRANSLATE);\n            if (src->hdr)"),
        ("            module_name(v->mod, src);\n            v->cbufs = out.cbufs;", "            lm3_cost(LM3_COMPILE);\n            module_name(v->mod, src);\n            v->cbufs = out.cbufs;"),
        # these lists are added to from the picture's thread, or while others wait for the lock
        ('        FILE *fp = fopen(vkc_file("vlayouts.bin"), "ab");\n        if (fp) { fwrite(&magic, 4, 1, fp); fwrite(l, sizeof *l, 1, fp); fclose(fp); }\n',
         '        struct { uint32_t magic; VLay l; } r;\n        memset(&r, 0, sizeof r);\n        r.magic = magic; r.l = *l;\n        lm3_append(vkc_file("vlayouts.bin"), &r, sizeof r);\n'),
        CUT('    if (!g_piperec_fp) g_piperec_fp = fopen(', "    if (g_piperec_fp) { fwrite("),
        ("    if (g_piperec_fp) { fwrite(&r, 1, sizeof r, g_piperec_fp); g_piperec_dirty = 1; }\n", '    lm3_append(vkc_file(rt16_on() ? "pipes16.bin" : "pipes.bin"), &r, sizeof r);\n'),
        ('    if (!g_extpiperec_fp) g_extpiperec_fp = fopen(vkc_file(EXTPIPES_FILE), "ab");\n    if (g_extpiperec_fp) { fwrite(&r, 1, sizeof r, g_extpiperec_fp); g_piperec_dirty = 1; }\n',
         "    lm3_append(vkc_file(EXTPIPES_FILE), &r, sizeof r);\n"),
        ('        FILE *lf = fopen(vkc_file("late_containers.txt"), "ab");\n        if (lf) { fprintf(lf, "%s\\n", g_prep_file[f].name); fclose(lf); }\n',
         '        lm3_append(vkc_file("late_containers.txt"), g_prep_file[f].name, strlen(g_prep_file[f].name));\n        lm3_append(vkc_file("late_containers.txt"), "\\n", 1);\n'),
        # the cache's files are in cache_writer.c's two; here a file is its data in memory, read from the front
        ("static VkShaderModule module_from_spv(uint64_t h) {",
         "typedef struct { char *data; size_t size, at; } Lm3Piece;\n"
         "static int piece_open(Lm3Piece *p, const char *path) { p->at = p->size = 0; return (p->data = lm3_cache_get(path, &p->size)) != NULL; }\n"
         "static size_t piece_read(Lm3Piece *p, void *to, size_t n) { if (n > p->size - p->at) n = p->size - p->at; memcpy(to, p->data + p->at, n); p->at += n; return n; }\n"
         "static VkShaderModule module_from_spv(uint64_t h) {"),
        ('    FILE *fp = fopen(path, "rb");\n    if (!fp) return NULL;\n    if (g_offline) { fclose(fp); return (VkShaderModule)(uintptr_t)1; }',
         "    size_t n;\n    uint32_t *words = lm3_cache_get(path, &n);\n    if (!words) return NULL;\n    if (g_offline) { free(words); return (VkShaderModule)(uintptr_t)1; }"),
        ("    fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);\n    uint32_t *words = n > 20 && n % 4 == 0 ? malloc((size_t)n) : NULL;\n"
         "    if (words && fread(words, 1, (size_t)n, fp) == (size_t)n && words[0] == 0x07230203) {", "    if (n > 20 && n % 4 == 0 && words[0] == 0x07230203) {"),
        ("    free(words); fclose(fp);\n    return mod;", "    free(words);\n    return mod;"),
        ('    FILE *fp = fopen(path, "rb");\n    if (!fp) return 0;\n    size_t got = fread(r, 1, sizeof *r, fp);\n    fclose(fp);\n',
         "    Lm3Piece p;\n    if (!piece_open(&p, path)) return 0;\n    size_t got = piece_read(&p, r, sizeof *r);\n    free(p.data);\n"),
        ('    FILE *fp = fopen(path, "rb");\n    if (!fp) return 0;\n    while (!have && fread(&e, 1, sizeof e, fp) == sizeof e)',
         "    Lm3Piece p;\n    if (!piece_open(&p, path)) return 0;\n    while (!have && piece_read(&p, &e, sizeof e) == sizeof e)"),
        ("stage_rec_read(src->stage, e.vh, &r);\n    fclose(fp);\n    return have;", "stage_rec_read(src->stage, e.vh, &r);\n    free(p.data);\n    return have;"),
        ('    FILE *fp = fopen(path, "rb");\n    if (fp) {\n        VarRec e;\n        while (!done && fread(&e, 1, sizeof e, fp) == sizeof e) {',
         "    Lm3Piece p;\n    if (piece_open(&p, path)) {\n        VarRec e;\n        while (!done && piece_read(&p, &e, sizeof e) == sizeof e) {"),
        ("InterlockedIncrement64(&R.modules); done = 1; }\n        }\n        fclose(fp);\n", "InterlockedIncrement64(&R.modules); done = 1; }\n        }\n        free(p.data);\n"),
        ('if ((fp = fopen(path, "rb")) != NULL) { nh = (int)fread(have, sizeof have[0], 8, fp); fclose(fp); }',
         "if (piece_open(&p, path)) { nh = (int)(piece_read(&p, have, sizeof have) / sizeof have[0]); free(p.data); }"),
        ("    FILE *fp = vkc_open(path);\n    if (fp) {\n        n = (int)fread(e, sizeof e[0], 32, fp);\n        fclose(fp);\n",
         "    Lm3Piece p;\n    if (piece_open(&p, path)) {\n        n = (int)(piece_read(&p, e, sizeof e) / sizeof e[0]);\n        free(p.data);\n"),
        ("    if ((fp = vkc_open(path)) == NULL) return;\n    n = (int)fread(ios, sizeof ios[0], 8, fp);\n    fclose(fp);\n",
         "    if (!piece_open(&p, path)) return;\n    n = (int)(piece_read(&p, ios, sizeof ios) / sizeof ios[0]);\n    free(p.data);\n"),
        ('    FILE *fp = fopen(path, "wb");\n    if (fp) { fwrite(words, 4, count, fp); fclose(fp); }\n', "    lm3_cache_put(path, 0, words, count * 4);\n"),
        ('if ((fp = fopen(path, "wb")) != NULL) { fwrite(&r, 1, sizeof r, fp); fclose(fp); }', "lm3_cache_put(path, 0, &r, sizeof r);"),
        ('if ((fp = fopen(path, "ab")) != NULL) { fwrite(&e, 1, sizeof e, fp); fclose(fp); }', "lm3_cache_put(path, 1, &e, sizeof e);"),
        ('if (!seen && nh < 8 && (fp = fopen(path, "ab")) != NULL) { fwrite(&src->iout, sizeof src->iout, 1, fp); fclose(fp); }',
         "if (!seen && nh < 8) lm3_cache_put(path, 1, &src->iout, sizeof src->iout);"),
        ('        if (!mx_translate(&in, &out)) { printf("nvn_vk: %s: machine code not translated: %s\\n", what, out.why); fflush(stdout); }\n',
         '        if (!mx_translate(&in, &out)) snprintf(why, sizeof why, "%s: %s", out.op, out.why);\n'),
        ("    if (s == 1 && v->ok && !v->temp && !src->rs) rs_pre_queue(",
         "    if (!v->ok) {                                  /* [lm3recomp] not translated, or refused by the compiler or the driver */\n"
         "        char glsl[1536];\n"
         "        uint64_t spv = 0;\n"
         "        if (s == 1 && !v->temp && lm3_fallback_glsl(glsl, sizeof glsl, src->iout)) {\n"
         "            v->cbufs = v->ssbos = v->ssbo_w = v->images = v->dep = v->tex_units = v->in_attr = v->out_attr = 0;\n"
         "            v->uses_alpha = v->nsmp = v->early = 0;\n"
         "            v->mod = module_from_glsl(1, glsl, \"stand-in fragment stage\", &spv);\n"
         "            v->h = fnv(fnv(fnv(v->hb, v->key, 16), &v->fo, 4), \"stand-in\", 8);\n"
         "            v->ok = v->stand_in = v->mod != NULL;\n"
         "        }\n"
         "        lm3_shader_miss(s, v->hb, src->serial, why, v->stand_in);\n"
         "    }\n"
         "    if (s == 1 && v->ok && !v->stand_in && !v->temp && !src->rs) rs_pre_queue("),
    ],
    "game_shim_eh.h": [
        ("void nro_catch_call(Ctx *c, void (*body)(Ctx *, uint64_t)) { host_catch_call(c, body); }\n", ""),      # nnunwind.c's
    ],
    # the packs that are there: src/runtime/dlc_nnfs.h
    "lm3_imports.c": [
        ('    {"_ZN2nn3aoc16ListAddOnContentEPiii", ret0},              /* no add-on content installed */\n', ""),
    ],
    # without SPIRV-Tools on the Mac too, where only the tests use it
    "vk_glslang_shim.c": [
        ("#if defined(__APPLE__) && !defined(AG_HAVE_SPVOPT)\n#define AG_HAVE_SPVOPT\n#endif\n", ""),
    ],
    "nvn_vk_draw.c": [
        ('{ nvn_vk_missing("a draw whose vertex, fragment or tessellation stage could not be translated or compiled (the log names the stage)"); return 0; }\n',
         "{ lm3_draw_left_out(); return 0; }\n"
         "    if (fs && fs->stand_in && R.blend_on) { lm3_draw_left_out(); return 0; }      /* [lm3recomp] shader_fallback.c says why */\n"),
        ('{ nvn_vk_missing("nvnCommandBufferDispatchCompute: the compute stage could not be translated or compiled (the log names the program)"); return; }\n',
         "{ lm3_draw_left_out(); return; }\n"),
    ],
}


def embed(folder):
    """#embed is newer than ps5-kit's clang 18: the file's bytes as numbers in its place."""
    for name in os.listdir(folder):
        if not name.endswith((".c", ".h")):
            continue
        path = os.path.join(folder, name)
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        if "#embed" not in text:
            continue

        def numbers(match):
            with open(os.path.join(folder, match[1]), "rb") as f:
                return ",".join(map(str, f.read()))
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(re.sub(r'^[ \t]*#embed "([^"]+)"[ \t]*$', numbers, text, flags=re.M))


def install_header(names, out):
    """sdklift_install.h as agbuild makes it (tables.rs, install_header), which does so only on the way to a Windows build."""
    with open(names, encoding="utf-8") as f:
        lines = [line.strip() for line in f if line.strip() and not line.startswith("#")]
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("static const char *const sdk_install_names[] = {\n" + "".join('    "%s",\n' % n for n in lines or [""]) + "};\n")


def copy(source, out):
    shutil.rmtree(out, ignore_errors=True)
    shutil.copytree(source, out)
    embed(out)


def main(source, out, game, game_out):
    copy(source, out)
    copy(game, game_out)
    install_header(os.path.join(game, "..", "lifter", "sdklift_install.txt"), os.path.join(out, "sdklift_install.h"))
    for name, pairs in PATCHES.items():
        path = os.path.join(game_out if name in GAME else out, name)
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        for pair in pairs:
            old, new = pair
            if text.count(old) != 1:
                sys.exit("STOP: this is another version of Affogato: %d times in %s, not once:\n%s" % (text.count(old), name, old))
            if isinstance(pair, CUT):
                start = text.index(old)
                end = text.find(new, start)
                if end < 0:
                    sys.exit("STOP: this is another version of Affogato: in %s this does not follow:\n%s" % (name, new))
                text = text[:start] + text[end:]
            else:
                text = text.replace(old, new)
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(text)
    print("patched: " + ", ".join(sorted(PATCHES)))


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
