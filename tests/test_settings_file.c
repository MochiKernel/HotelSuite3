#include "settings_file.h"
#include "check.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char ini[500], mods[500];
static void on_disk(const char *path, const char *want) {
    char got[100] = "";
    FILE *f = fopen(path, "rb");
    CHECK(f);
    got[fread(got, 1, sizeof got - 1, f)] = 0;
    fclose(f);
    CHECK(!strcmp(got, want));
}
static void *many(void *path) {
    for (int i = 0; i < 500; i++) {
        size_t n;
        char text[40];
        snprintf(text, sizeof text, "value = %d\n", i);
        CHECK(lm3_settings_save(path, text, strlen(text)));
        char *got = lm3_settings_load(path, &n);
        CHECK(got && n == strlen(text) && !strcmp(got, text));      /* at once, written or not */
        free(got);
    }
    return NULL;
}
int main(int argc, char **argv) {
    size_t n;
    pthread_t a, b;
    (void)argc;
    snprintf(ini, sizeof ini, "%s/graphics.ini", argv[1]);
    snprintf(mods, sizeof mods, "%s\\mods.ini", argv[1]);
    CHECK(!lm3_settings_load(ini, &n) && lm3_settings_drain(0) == 0);
    CHECK(!pthread_create(&a, NULL, many, ini) && !pthread_create(&b, NULL, many, mods));
    pthread_join(a, NULL), pthread_join(b, NULL);
    CHECK(lm3_settings_drain(5000) == 0);
    on_disk(ini, "value = 499\n"), *strrchr(mods, '\\') = '/', on_disk(mods, "value = 499\n");
    CHECK(lm3_settings_save("/no/such/folder/x.ini", "x", 1) && lm3_settings_drain(5000) == 0);      /* must not hang */
    on_disk(ini, "value = 499\n");
    char list[500], other[500], want[100] = "", one[8];      /* added to, in order */
    snprintf(list, sizeof list, "%s/list", argv[1]), snprintf(other, sizeof other, "%s/other", argv[1]);
    for (int i = 0; i < 20; i++) snprintf(one, sizeof one, "%d,", i), strcat(want, one), lm3_append(list, one, strlen(one)), lm3_append(i % 3 ? list : other, "", 0);
    CHECK(lm3_settings_drain(5000) == 0);
    on_disk(list, want), on_disk(other, "");
    puts("settings_file: ok");
    return 0;
}
