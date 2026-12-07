// Most of this code has been taken from ps4debug
// https://github.com/kruniak/ps4debug
//

#include "read_ini.h"
#include "hooks.h"

#include <ps5/kernel.h>
#include <sys/syscall.h>

// Example struct layout for FreeBSD 11 amd64
struct sysent {
    int64_t  sy_narg;               // +0x00 (padded to 8 bytes)
    void    *sy_call;               // +0x08
    uint32_t sy_auevent;            // +0x10
    uint32_t pad;                   // +0x14
    void    *sy_systrace_args_func; // +0x18
    uint32_t sy_entry;              // +0x20
    uint32_t sy_return;             // +0x24
    uint32_t sy_flags;              // +0x28
    uint32_t sy_thrcnt;             // +0x2C
};

static int k_strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return *(const unsigned char *)a - *(const unsigned char *)b;
}

void install_syscall(uint32_t n, void *func) {
}
int install_syscall_hooks(void) {
  return 0;
}