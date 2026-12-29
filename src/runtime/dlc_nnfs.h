/* For nnfs.c, before its table of functions: the game's add-on content. The folder of pack 1 is %LM3_DLC1%, of pack 2 %LM3_DLC2%
   (src/platform/main_ps5.c sets them); a pack without a folder is not installed. The game asks once at its start for the list,
   mounts each pack as "aoc<n>" and looks for a file there when it needs one of a pack (main+0xb5dab4, main+0xb60150). */
enum { DLC_PACKS = 2 };
static const char *dlc_folder(int pack) {
    static const char *const names[DLC_PACKS] = {"LM3_DLC1", "LM3_DLC2"};
    const char *folder = pack >= 1 && pack <= DLC_PACKS ? getenv(names[pack - 1]) : NULL;
    return folder && folder[0] && is_dir(folder) ? folder : NULL;
}
static void aoc_ListAddOnContent(Ctx *c) {               /* (int *indices, int offset, int count): how many it wrote */
    const int offset = (int)A1, room = (int)A2;
    int seen = 0, n = 0;
    for (int pack = 1; pack <= DLC_PACKS; pack++)
        if (dlc_folder(pack) && seen++ >= offset && n < room) wr32(A0 + 4u * (unsigned)n++, (uint32_t)pack);
    printf("dlc: %d packs installed\n", seen);
    RET(n);
}
static void fs_QueryMountAddOnContentCacheSize(Ctx *c) { /* (size_t *out, int index) */
    const char *folder = dlc_folder((int)A1);
    uint32_t dirs = 1, files = 0;
    uint64_t dir_bytes = 0x18, file_bytes = 0;
    if (!folder) { RET(RESULT_TARGET_NOT_FOUND); return; }
    romfs_walk(folder, &dirs, &files, &dir_bytes, &file_bytes);
    wr64(A0, 4ull * romfs_buckets(dirs) + dir_bytes + 4ull * romfs_buckets(files) + file_bytes);
    RET(0);
}
static void fs_MountAddOnContent(Ctx *c) {               /* (const char *name, int index, cache buffer, cache size) */
    const char *folder = dlc_folder((int)A1);
    const uint32_t r = folder ? mount_add(STR(0), MK_ROM, folder) : RESULT_TARGET_NOT_FOUND;
    printf("dlc: pack %d as \"%s\": %s (%x)\n", (int)A1, STR(0), folder ? folder : "not installed", r);
    RET(r);
}
