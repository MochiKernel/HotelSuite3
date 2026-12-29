/* The console, for Affogato: where things are, and how a program ends. */
#ifndef LM3_PLATFORM_PS5_H
#define LM3_PLATFORM_PS5_H
#include <vulkan/vulkan.h>

#include <signal.h>
#define LM3_APP "/app0"                 /* the program's folder: eboot.bin, main.elf, sdk.elf */
#define LM3_DATA "/data/lm3recomp"      /* the .nup, and what the program writes: romfs/, log.txt, config/, save/, mods/, cache/ */

extern VkInstance lm3_vulkan;
__attribute__((noreturn)) void lm3_quit(void);

void lm3_crash(int sig, siginfo_t *info, void *context);                       /* crash.c */
#endif
