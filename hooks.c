// Most of this code has been taken from ps4debug
// https://github.com/kruniak/ps4debug
//

#include "ini.h"
#include "hooks.h"

#include <stdio.h>
#include <ps5/kernel.h>
#include <sys/syscall.h>

#define GOLDHEN_PLUGIN_INI_FILE_PATH "/data/GoldHEN/plugins.ini"

void install_syscall(uint32_t n, void *func) {
}
int install_syscall_hooks(void) {
    int n;

    /* Read the whole file into the static table, once */
    n = ini_load(GOLDHEN_PLUGIN_INI_FILE_PATH);
    if (n < 0) {
        fprintf(stderr, "%s: %s", GOLDHEN_PLUGIN_INI_FILE_PATH, ini_strerror(n));
        if (ini_error_line() > 0)
            fprintf(stderr, " (line %d)", ini_error_line());
        fputc('\n', stderr);
        return -1;
    }
    return 0;
}