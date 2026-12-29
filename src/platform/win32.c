/* The Win32 names of Affogato's plat.h that plat_posix.c cannot give on the PS5: memory, fibers, modules, the end of the
   program. scripts/affogato_patch.py takes Linux's versions of these out of plat_posix.c; the rest of that file is used. */
#include "plat.h"
#include "posix/win32_absent.h"
#include "fiber.h"
#include "memory.h"
#include "platform_ps5.h"

/* ---- memory (memory.c) ---- */

static int bits_of(DWORD protection) {
    switch (protection & 0xff) {
    case PAGE_READONLY: case PAGE_EXECUTE_READ: return LM3_READ;
    case PAGE_READWRITE: case PAGE_EXECUTE_READWRITE: return LM3_RW;
    default: return LM3_NONE;
    }
}
static uintptr_t first_page(const void *at) { return (uintptr_t)at & ~(uintptr_t)4095; }
static size_t pages(const void *at, SIZE_T size) { return (((uintptr_t)at + size + 4095) & ~(uintptr_t)4095) - first_page(at); }

LPVOID VirtualAlloc(LPVOID at, SIZE_T size, DWORD type, DWORD protection) {
    const int bits = bits_of(protection);
    if (!(type & MEM_RESERVE)) return lm3_mem_commit(first_page(at), pages(at, size), bits) ? NULL : at;
    int what = type & MEM_COMMIT ? LM3_BACKED : 0;
    if (what && type & MEM_WRITE_WATCH && bits == LM3_RW) what |= LM3_WATCHED;
    void *p = lm3_mem_map((uintptr_t)at, size, what);
    if (!p) printf("memory: %zu KB at %p (type %#x) could not be had\n", (size_t)size >> 10, at, (unsigned)type);
    else if (what && bits != LM3_RW) lm3_mem_protect((uintptr_t)p, size, bits);
    return p;
}
BOOL VirtualFree(LPVOID at, SIZE_T size, DWORD type) {
    return !(type & MEM_DECOMMIT ? lm3_mem_drop(first_page(at), pages(at, size)) : lm3_mem_unmap(at));
}
SIZE_T VirtualQuery(LPCVOID at, MEMORY_BASIC_INFORMATION *info, SIZE_T size) {
    uintptr_t start, end;
    int bits;
    if (size < sizeof *info) return 0;
    memset(info, 0, sizeof *info);
    const int state = lm3_mem_query((uintptr_t)at, &start, &end, &bits);
    info->BaseAddress = (void *)first_page(at);
    info->RegionSize = end - first_page(at);
    info->State = state == 2 ? MEM_COMMIT : state ? MEM_RESERVE : MEM_FREE;
    info->Protect = info->AllocationProtect = bits & LM3_WRITE ? PAGE_READWRITE : bits ? PAGE_READONLY : PAGE_NOACCESS;
    if (state) info->AllocationBase = (void *)start, info->Type = 0x20000;      /* MEM_PRIVATE */
    return sizeof *info;
}
BOOL VirtualProtect(LPVOID at, SIZE_T size, DWORD protection, DWORD *old) {
    MEMORY_BASIC_INFORMATION info;
    if (old) *old = VirtualQuery(at, &info, sizeof info) ? info.Protect : PAGE_NOACCESS;
    return !lm3_mem_protect(first_page(at), pages(at, size), bits_of(protection));
}
BOOL IsBadReadPtr(const void *p, UINT_PTR size) {
    MEMORY_BASIC_INFORMATION info;
    const uintptr_t end = (uintptr_t)p + (size ? size : 1);
    if (!p) return TRUE;
    for (uintptr_t a = (uintptr_t)p; a < end; a = (uintptr_t)info.BaseAddress + info.RegionSize)
        if (!VirtualQuery((void *)a, &info, sizeof info) || info.State != MEM_COMMIT || info.Protect == PAGE_NOACCESS) return TRUE;
    return FALSE;
}
UINT GetWriteWatch(DWORD flags, PVOID at, SIZE_T size, PVOID *list, ULONG_PTR *count, ULONG *page) {
    size_t n = 0;
    *page = 4096;
    if (!lm3_mem_written(first_page(at), pages(at, size), (flags & WRITE_WATCH_FLAG_RESET) != 0, list, *count, &n)) return 1;
    *count = n;
    return 0;
}
UINT ResetWriteWatch(LPVOID at, SIZE_T size) { return !lm3_mem_written(first_page(at), pages(at, size), 1, NULL, 0, NULL); }

void GetSystemInfo(SYSTEM_INFO *info) {
    memset(info, 0, sizeof *info);
    const long cores = sysconf(_SC_NPROCESSORS_ONLN);
    info->wProcessorArchitecture = 9;                                           /* AMD64 */
    info->dwPageSize = 4096;
    info->dwAllocationGranularity = 0x10000;
    info->lpMinimumApplicationAddress = (void *)0x10000;
    info->lpMaximumApplicationAddress = (void *)0xffffffffffull;                /* the console gives nothing past 1 TB */
    info->dwNumberOfProcessors = cores > 0 ? (DWORD)cores : 1;
    info->dwActiveProcessorMask = cores >= 64 ? ~(DWORD_PTR)0 : ((DWORD_PTR)1 << info->dwNumberOfProcessors) - 1;
}

/* ---- fibers (fiber.c) ---- */

typedef struct { lm3_fiber *fiber; void *stack; LPFIBER_START_ROUTINE run; void *arg; } Fiber;
static __thread Fiber *running;

DWORD FlsAlloc(void (*end)(PVOID)) { pthread_key_t k; return pthread_key_create(&k, end) ? FLS_OUT_OF_INDEXES : (DWORD)k; }

static void fiber_main(void *p) {
    Fiber *f = p;
    f->run(f->arg);
    plat_exit_process(70);                                                      /* a fiber's function never returns */
}
LPVOID ConvertThreadToFiber(LPVOID arg) {
    Fiber *f = calloc(1, sizeof *f);
    if (!f || !(f->fiber = lm3_fiber_of_thread())) { free(f); return NULL; }
    f->arg = arg;
    return running = f;
}
LPVOID CreateFiberEx(SIZE_T commit, SIZE_T reserve, DWORD flags, LPFIBER_START_ROUTINE run, LPVOID arg) {
    (void)commit, (void)flags;
    const size_t size = reserve ? (reserve + 0xffff) & ~(size_t)0xffff : (size_t)1 << 20;
    Fiber *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->run = run, f->arg = arg;
    if ((f->stack = lm3_mem_map(0, size, LM3_STACK)) && (f->fiber = lm3_fiber_new(f->stack, size, fiber_main, f))) return f;
    if (f->stack) lm3_mem_unmap(f->stack);
    free(f);
    return NULL;
}
void SwitchToFiber(LPVOID to) {
    Fiber *from = running;
    running = to;
    lm3_fiber_switch(from->fiber, running->fiber);
}
void DeleteFiber(LPVOID p) {
    Fiber *f = p;
    if (f->stack) lm3_mem_unmap(f->stack);
    lm3_fiber_free(f->fiber);
    free(f);
}

/* ---- modules: everything is linked into the program ---- */

VkInstance lm3_vulkan;                                                          /* nvn_vk.c's, once it is made */
PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);
extern const char program[] __asm__("__executable_start") __attribute__((weak));
#define PROGRAM ((HMODULE)program)
static char vulkan_module, opus_module, glslang_module;

int opus_decoder_get_size(int channels);
int opus_decoder_init(void *decoder, int rate, int channels);
int opus_decode(void *decoder, const unsigned char *data, int size, int16_t *out, int room, int fec);
int ag_glsl_to_spirv(int stage, const char *glsl, uint32_t **words, size_t *count, char *log, size_t room);     /* vk_glslang_shim.c */
void ag_spirv_free(uint32_t *words);
int ag_glsl_has_spvopt(void);
void ag_glsl_set_spvopt(long words);
void game_eh_bind(void) __attribute__((weak));                                  /* the translated game's */

HMODULE LoadLibraryA(LPCSTR name) {
    if (!strcasecmp(name, "vulkan-1.dll")) return (HMODULE)&vulkan_module;
    if (!strcasecmp(name, "libopus-0.dll")) return (HMODULE)&opus_module;
    if (!strcasecmp(name, "ag_glslang.dll")) return (HMODULE)&glslang_module;
    return NULL;                                                                /* not here: Windows' own, Steam */
}
void *GetProcAddress(HMODULE module, LPCSTR name) {
    static const struct { const char *name; void *at; } known[] = {
        {"opus_decoder_get_size", (void *)opus_decoder_get_size}, {"opus_decoder_init", (void *)opus_decoder_init},
        {"opus_decode", (void *)opus_decode}, {"ag_glsl_to_spirv", (void *)ag_glsl_to_spirv}, {"ag_spirv_free", (void *)ag_spirv_free},
        {"ag_glsl_has_spvopt", (void *)ag_glsl_has_spvopt}, {"ag_glsl_set_spvopt", (void *)ag_glsl_set_spvopt}, {"game_eh_bind", (void *)game_eh_bind}};
    if (module == (HMODULE)&vulkan_module) return (void *)vk_icdGetInstanceProcAddr(lm3_vulkan, name);
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (!strcmp(name, known[i].name)) return known[i].at;
    return NULL;
}
HMODULE GetModuleHandleA(LPCSTR name) { return name ? NULL : PROGRAM; }
BOOL GetModuleHandleExA(DWORD flags, LPCSTR of, HMODULE *module) {
    *module = flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS ? PROGRAM : GetModuleHandleA(of);
    return *module != NULL;
}
/* Asked for the program's folder, to put settings, mods and reports in and beside it: so not the read-only /app0. */
DWORD GetModuleFileNameA(HMODULE module, LPSTR out, DWORD room) {
    (void)module;
    const int n = snprintf(out, room, "%s", LM3_DATA "/bin/eboot.bin");
    return n < (int)room ? (DWORD)n : 0;
}

/* ---- the end ---- */

void (*plat_exit_hook)(int code);
void plat_exit_process(int code) {
    fflush(NULL);
    if (plat_exit_hook) plat_exit_hook(code);
    lm3_quit();
}
void RaiseException(DWORD code, DWORD flags, DWORD n, const ULONG_PTR *args) { (void)code, (void)flags, (void)n, (void)args; }
