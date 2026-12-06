/*
 * ini.h - read values from .ini files
 */
#pragma once

#ifndef INI_H
#define INI_H

#include <stddef.h>   /* size_t */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <sys/mman.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Look up `key` inside `[section]` of the .ini file at `path`.
 *
 * On success, copies the value into `out` (at most out_size - 1 chars,
 * always null-terminated) and returns 1.
 * Returns 0 if the file can't be opened or the key isn't found.
 *
 * Whitespace around keys and values, Windows line endings (\r\n),
 * comment lines (; or #) and surrounding double quotes are handled.
 */
int get_ini_value(const char *path, const char *section, const char *key,
                  char *out, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* INI_H */
