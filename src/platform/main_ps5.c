/* The program's start and end on the console. */
#include "platform_ps5.h"
#include "trophies.h"
#include "log.h"
#include "memory.h"
#include "nup.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

void platform_init(const char *title);                                          /* ps5-kit's platform.c */
int sceSystemServiceLoadExec(const char *path, const char *const *args);
int lm3_boot(int argc, char **argv);                                            /* Affogato's boot.c: its main() */
void plat_exit_process(int code);
extern int __argc;                                                              /* Affogato's plat_posix.c */
extern char **__argv;

/* exit() and _exit() count as a crash on the console; this is how a program closes itself. */
void lm3_quit(void) {
    sceSystemServiceLoadExec("exit", NULL);
    for (;;) sleep(1);
}

struct notification { uint8_t reserved[45]; char message[3075]; };
int sceKernelSendNotificationRequest(int device, struct notification *request, size_t size, int blocking);
/* on the console's screen: there is no picture of ours yet */
static void tell(const char *text) {
    static struct notification note;
    lm3_log("%s", text);
    snprintf(note.message, sizeof note.message, "%s", text);
    sceKernelSendNotificationRequest(0, &note, sizeof note, 0);
}
static void unpacking(int percent) {
    char text[80];
    if (percent % 10) return;
    snprintf(text, sizeof text, "Unpacking the game's data: %d %%", percent);
    tell(text);
}
static void unpacking_dlc(int percent) {
    static int told;
    (void)percent;
    if (!told++) tell("Unpacking the DLC");
}
/* The game starts without a pack that is not there or cannot be read. */
static void find_dlc(void) {
    static const char *const names[] = {"LM3_DLC1", "LM3_DLC2"};
    mkdir(LM3_DATA "/dlc", 0777);
    for (int i = 0; i < 2; i++) {
        char ready[64], out[64], why[700];
        snprintf(ready, sizeof ready, "%s/dlc/%d", LM3_APP, i + 1);
        snprintf(out, sizeof out, "%s/dlc/%d", LM3_DATA, i + 1);
        const char *folder = lm3_nup_dlc(i + 1, ready, LM3_DATA, out, unpacking_dlc, why, sizeof why);
        if (folder) setenv(names[i], folder, 1);
        else if (why[0]) tell(why);
        lm3_log("dlc %d: %s", i + 1, folder ? folder : "not there");
    }
}

int main(void) {
    static char program[] = LM3_APP "/eboot.bin", image[] = LM3_APP "/main.elf";
    static char *args[] = {program, image, NULL};
    static const char *const folders[] = {"", "/bin", "/config", "/save", "/mods", "/cache"};
    platform_init("lm3recomp");
    lm3_mem_signal_stack();
    lm3_mem_lost = lm3_crash;
    lm3_mem_catch();
    for (size_t i = 0; i < sizeof folders / sizeof *folders; i++) {
        char path[64];
        snprintf(path, sizeof path, "%s%s", LM3_DATA, folders[i]);
        mkdir(path, 0777);
    }
    lm3_log_start(getenv("LM3_LOG_DIR"));
    char why[700] = "";
    const char *romfs = lm3_nup_romfs(LM3_APP "/romfs", LM3_DATA, LM3_DATA "/romfs", unpacking, why, sizeof why);
    if (!romfs) {
        tell(why);
        lm3_log_finish(1);
        lm3_quit();
    }
    find_dlc();
    lm3_trophies_start(LM3_DATA "/trophies.txt", tell);
    setenv("AG_ROMFS", romfs, 0);
    setenv("AG_USERDATA", LM3_DATA "/save", 0);
    setenv("AG_DATA", LM3_DATA, 0);
    setenv("AG_VK_CACHE", LM3_DATA "/cache/vk", 0);     /* translated shaders and the driver's pipelines: the next start is faster */
    setenv("AG_MODS", LM3_DATA "/mods", 0);
    setenv("AG_VOLUME", "100", 0);                       /* Affogato is silent when the program has not its own name */
    setenv("AG_VK_GPUTIME", "1", 0);                     /* the GPU's time for a frame in the log: how much is left for 60 fps and 4K */
    setenv("AG_CODE_PREFETCH", "0", 1);                  /* it reads the program's code, which the console only lets run */
    __argc = 2, __argv = args;
    plat_exit_process(lm3_boot(2, args));
}
