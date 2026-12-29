/* For nnfs.c, before its table of functions: the user's save data is src/runtime/save_mem.c's. Everything else, and the save
   data too should its folder not be readable, stays Affogato's. */
#include "memory.h"
#include "save_mem.h"
#include "trophies.h"

static int in_memory(const char *guest, char *rel, uint32_t *result) {
    Mount *m = NULL;
    fs_lock();
    *result = split_path(guest, &m, rel);
    const int ours = !*result && m->kind == MK_MEM;
    fs_unlock();
    return ours;
}
static uint32_t parent_missing(const char *rel) {
    char parent[MAX_PATH];
    snprintf(parent, sizeof parent, "%s", rel);
    char *s = strrchr(parent, '\\');
    if (!s) return 0;
    *s = 0;
    return lm3_save_type(parent) == LM3_SAVE_FOLDER ? 0 : RESULT_PATH_NOT_FOUND;
}

static void mem_MountSaveData(Ctx *c) {
    static int recovered;
    char dir[MAX_PATH];
    save_dir(dir, "save");
    if (!save_exists()) { fs_MountSaveData(c); return; }
    if (!recovered) recovered = 1, journal_recover(dir);      /* what an earlier build left */
    const uint32_t r = mount_add(STR(0), MK_MEM, dir);
    if (!r && !lm3_save_mount(dir)) { fs_Unmount(c); fs_MountSaveData(c); return; }
    RET(r);
}
static void mem_Unmount(Ctx *c) {
    const char *name = STR(0);
    fs_lock();
    const Mount *m = name ? mount_find(name, strlen(name)) : NULL;
    if (m && m->kind == MK_MEM) lm3_save_unmount();
    fs_unlock();
    fs_Unmount(c);
}
static void mem_EnsureSaveData(Ctx *c) { if (save_exists()) RET(0); else fs_EnsureSaveData(c); }
static void mem_MountSaveDataReadOnly(Ctx *c) { lm3_save_drain(20000); fs_MountSaveDataReadOnly(c); }      /* that one reads the folder */
static void mem_Commit(Ctx *c) {
    const char *name = STR(0);
    fs_lock();
    const Mount *m = name ? mount_find(name, strlen(name)) : NULL;
    const int ours = m && m->kind == MK_MEM;
    fs_unlock();
    if (!ours) { fs_Commit(c); return; }
    RET(lm3_save_commit() ? RESULT_WRITE_FILE_OPEN : 0);
}
static void mem_OpenFile(Ctx *c) {
    char rel[MAX_PATH];
    uint32_t r;
    if (!in_memory(STR(1), rel, &r)) {
        if (STR(1) && strstr(STR(1), "credits.txt")) lm3_trophies_credits();
        fs_OpenFile(c);
        return;
    }
    struct lm3_save_file *f = lm3_save_open(rel, (int)(A2 & 7));
    wr64(A0, (uint64_t)(uintptr_t)f);
    RET(f ? 0 : RESULT_PATH_NOT_FOUND);
}
#define FILE_OF(value) ((struct lm3_save_file *)(uintptr_t)(value))
static void mem_CloseFile(Ctx *c) { if (lm3_save_is(FILE_OF(A0), NULL)) lm3_save_close(FILE_OF(A0)); else fs_CloseFile(c); }
static void mem_ReadFile(Ctx *c) {
    if (!lm3_save_is(FILE_OF(A0), NULL)) { fs_ReadFile(c); return; }
    lm3_mem_touch((uintptr_t)A2, A3);
    RET(lm3_save_read(FILE_OF(A0), A1, (void *)(uintptr_t)A2, A3) == A3 ? 0 : RESULT_OUT_OF_RANGE);
}
static void mem_ReadFileCount(Ctx *c) {
    if (!lm3_save_is(FILE_OF(A1), NULL)) { fs_ReadFileCount(c); return; }
    lm3_mem_touch((uintptr_t)A3, A4);
    wr64(A0, lm3_save_read(FILE_OF(A1), A2, (void *)(uintptr_t)A3, A4));
    RET(0);
}
static void mem_WriteFile(Ctx *c) {
    int mode;
    if (!lm3_save_is(FILE_OF(A0), &mode)) { fs_WriteFile(c); return; }
    if (!(mode & 2)) RET(RESULT_WRITE_NOT_PERMITTED);
    else if (!(mode & 4) && A1 + A3 > lm3_save_size(FILE_OF(A0))) RET(RESULT_NO_APPEND);
    else RET(!A3 || lm3_save_write(FILE_OF(A0), A1, (const void *)(uintptr_t)A2, A3) ? 0 : RESULT_GENERIC_FAILURE);
}
static void mem_FlushFile(Ctx *c) { if (lm3_save_is(FILE_OF(A0), NULL)) RET(0); else fs_FlushFile(c); }
static void mem_SetFileSize(Ctx *c) {
    int mode;
    if (!lm3_save_is(FILE_OF(A0), &mode)) { fs_SetFileSize(c); return; }
    RET(!(mode & 2) ? RESULT_WRITE_NOT_PERMITTED : lm3_save_resize(FILE_OF(A0), A1) ? 0 : RESULT_GENERIC_FAILURE);
}
static void mem_GetFileSize(Ctx *c) {
    if (!lm3_save_is(FILE_OF(A1), NULL)) { fs_GetFileSize(c); return; }
    wr64(A0, lm3_save_size(FILE_OF(A1)));
    RET(0);
}
static uint32_t mem_create(const char *rel, uint64_t size, int folder) {
    if (lm3_save_type(rel) != LM3_SAVE_NONE) return RESULT_PATH_ALREADY_EXISTS;
    const uint32_t r = parent_missing(rel);
    return r ? r : lm3_save_create(rel, size, folder) ? 0 : RESULT_GENERIC_FAILURE;
}
static void mem_CreateFile(Ctx *c) {
    char rel[MAX_PATH];
    uint32_t r;
    if (in_memory(STR(0), rel, &r)) RET(mem_create(rel, A1, 0)); else fs_CreateFile(c);
}
static void mem_CreateDirectory(Ctx *c) {
    char rel[MAX_PATH];
    uint32_t r;
    if (in_memory(STR(0), rel, &r)) RET(mem_create(rel, 0, 1)); else fs_CreateDirectory(c);
}
static void mem_DeleteFile(Ctx *c) {
    char rel[MAX_PATH];
    uint32_t r;
    if (!in_memory(STR(0), rel, &r)) { fs_DeleteFile(c); return; }
    RET(lm3_save_type(rel) == LM3_SAVE_FILE && lm3_save_delete(rel) ? 0 : RESULT_PATH_NOT_FOUND);
}
static void mem_RenameFile(Ctx *c) {
    char rel[MAX_PATH], to[MAX_PATH];
    uint32_t r;
    if (!in_memory(STR(0), rel, &r) || !in_memory(STR(1), to, &r)) { fs_RenameFile(c); return; }
    if (lm3_save_type(rel) != LM3_SAVE_FILE) { RET(RESULT_PATH_NOT_FOUND); return; }
    if (lm3_save_type(to) != LM3_SAVE_NONE) { RET(RESULT_PATH_ALREADY_EXISTS); return; }
    r = parent_missing(to);
    RET(r ? r : lm3_save_rename(rel, to) ? 0 : RESULT_GENERIC_FAILURE);
}
static void mem_GetEntryType(Ctx *c) {
    char rel[MAX_PATH];
    uint32_t r;
    if (!in_memory(STR(1), rel, &r)) { fs_GetEntryType(c); return; }
    const int type = lm3_save_type(rel);
    if (type == LM3_SAVE_NONE) { RET(RESULT_PATH_NOT_FOUND); return; }
    wr32(A0, type == LM3_SAVE_FILE);
    RET(0);
}
/* nnfsdir.c: 1 when the folder is in memory; *result is then 0 or the error */
int lm3_save_folder(const char *guest, char rel[MAX_PATH], uint32_t *result) {
    if (!in_memory(guest, rel, result)) return 0;
    *result = lm3_save_type(rel) == LM3_SAVE_FOLDER ? 0 : RESULT_PATH_NOT_FOUND;
    return 1;
}
#define fs_MountSaveData mem_MountSaveData
#define fs_Unmount mem_Unmount
#define fs_EnsureSaveData mem_EnsureSaveData
#define fs_MountSaveDataReadOnly mem_MountSaveDataReadOnly
#define fs_Commit mem_Commit
#define fs_OpenFile mem_OpenFile
#define fs_CloseFile mem_CloseFile
#define fs_ReadFile mem_ReadFile
#define fs_ReadFileCount mem_ReadFileCount
#define fs_WriteFile mem_WriteFile
#define fs_FlushFile mem_FlushFile
#define fs_SetFileSize mem_SetFileSize
#define fs_GetFileSize mem_GetFileSize
#define fs_CreateFile mem_CreateFile
#define fs_CreateDirectory mem_CreateDirectory
#define fs_DeleteFile mem_DeleteFile
#define fs_RenameFile mem_RenameFile
#define fs_GetEntryType mem_GetEntryType
