/* log.txt and shader_miss.log in /data/lm3recomp. See log.c. */
#ifndef LM3_LOG_H
#define LM3_LOG_H

/* Opens the logs in `dir` (NULL: /data/lm3recomp) and moves stdout and stderr into log.txt. Call first thing in main().
   0, or -1 when there is no log; the game goes on without one. */
int lm3_log_start(const char *dir);
/* One line into log.txt / shader_miss.log, from any thread. Never touches a file: a writer thread does. */
void lm3_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void lm3_log_miss(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Writes what is left, now. Affogato's plat_exit_hook: every end of the program that it starts itself comes through here. */
void lm3_log_finish(int code);
/* Called about once a second by the writer thread (trace.c's stall check). */
extern void (*lm3_log_each_second)(void);

#endif
