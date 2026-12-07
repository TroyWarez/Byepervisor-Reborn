/*
 * ini.h - load an entire .ini file into static memory (no malloc)
 *
 * Usage:
 *     if (ini_load("config.ini") < 0) { ...error... }
 *     const char *mode = ini_get("deploy", "mode");
 *
 * All sections, keys and values are stored in a fixed-size static array
 * inside ini.c. Pointers returned by ini_get() / ini_entry_at() stay valid
 * until the next call to ini_load().
 *
 * Not thread-safe: there is one shared table, holding one file at a time.
 */

#ifndef INI_H
#define INI_H

/* ---- Size limits ----------------------------------------------------
 * Override at compile time if you need more room, e.g.
 *     gcc -DINI_MAX_VALUE=1024 -DINI_MAX_ENTRIES=256 ...
 * Use the same values for every file you compile.
 * Memory used = INI_MAX_ENTRIES * (SECTION + KEY + VALUE) bytes.
 * --------------------------------------------------------------------- */
#ifndef INI_MAX_ENTRIES
#define INI_MAX_ENTRIES 128    /* total key=value pairs across all sections */
#endif

#ifndef INI_MAX_SECTION
#define INI_MAX_SECTION 64     /* section name length, including '\0' */
#endif

#ifndef INI_MAX_KEY
#define INI_MAX_KEY 64         /* key length, including '\0' */
#endif

#ifndef INI_MAX_VALUE
#define INI_MAX_VALUE 512      /* value length, including '\0' (room for long paths) */
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* One key = value pair. Keys that appear before any [section]
 * get an empty section name "". */
typedef struct {
    char section[INI_MAX_SECTION];
    char key[INI_MAX_KEY];
    char value[INI_MAX_VALUE];
} ini_entry;

/* Error codes returned by ini_load() */
enum {
    INI_ERR_OPEN     = -1,  /* file could not be opened */
    INI_ERR_SYNTAX   = -2,  /* line is not [section], key = value, or a comment */
    INI_ERR_TOO_LONG = -3,  /* a line, section, key or value exceeds the limits */
    INI_ERR_FULL     = -4   /* more than INI_MAX_ENTRIES keys */
};

/*
 * Read every key in the file at `path` into the static table, replacing
 * anything loaded before. If a key appears twice in the same section,
 * the last value wins.
 *
 * Returns the number of keys loaded (>= 0), or a negative INI_ERR_* code.
 * On error, ini_error_line() gives the line number (0 if not line-related).
 */
int ini_load(const char *path);

/* Value of `key` in `[section]` (use "" for keys before any section),
 * or NULL if not found. */
const char *ini_get(const char *section, const char *key);

/* Number of keys currently loaded. */
int ini_count(void);

/* Entry number `index` (0 .. ini_count()-1), in file order, or NULL. */
const ini_entry *ini_entry_at(int index);

/* Line number where the last ini_load() failed, or 0. */
int ini_error_line(void);

/* Human-readable message for an INI_ERR_* code. */
const char *ini_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* INI_H */
