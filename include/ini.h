/*
 * ini.h - load an entire .ini file into static memory (no malloc)
 *
 * Supports two kinds of lines inside a [section]:
 *     key = value                                (looked up with ini_get)
 *     /data/GoldHEN/plugins/game_patch.prx       (bare line, no '=')
 *
 * Usage:
 *     if (ini_load("plugins.ini") < 0) { ...error... }
 *
 *     const char *paths[32];
 *     int n = ini_get_section("CUSA02084", paths, 32);
 *
 *     const char *mode = ini_get("deploy", "mode");
 *
 * All sections, keys and values are stored in a fixed-size static array.
 * Pointers returned by ini_get() / ini_get_section() / ini_entry_at()
 * stay valid until the next call to ini_load().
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
#define INI_MAX_ENTRIES 128    /* total entries (lines) across all sections */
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

/* One line of the file.
 *   key = value  ->  key = "key",  value = "value"
 *   bare line    ->  key = "",     value = the whole line
 * Lines that appear before any [section] get an empty section name "". */
typedef struct {
    char section[INI_MAX_SECTION];
    char key[INI_MAX_KEY];
    char value[INI_MAX_VALUE];
} ini_entry;

/* Error codes returned by ini_load() */
enum {
    INI_ERR_OPEN     = -1,  /* file could not be opened */
    INI_ERR_SYNTAX   = -2,  /* unclosed [section, or "= value" with no key */
    INI_ERR_TOO_LONG = -3,  /* a line, section, key or value exceeds the limits */
    INI_ERR_FULL     = -4   /* more than INI_MAX_ENTRIES entries */
};

/*
 * Read every line of the file at `path` into the static table, replacing
 * anything loaded before. If a key appears twice in the same section,
 * the last value wins. Bare lines are all kept, in file order.
 *
 * A line containing '=' is treated as key = value; any other non-comment
 * line is a bare value.
 *
 * Returns the number of entries loaded (>= 0), or a negative INI_ERR_* code.
 * On error, ini_error_line() gives the line number (0 if not line-related).
 */
int ini_load(const char *path);

/* Value of `key` in `[section]` (use "" for keys before any section),
 * or NULL if not found. */
const char *ini_get(const char *section, const char *key);

/*
 * Collect every value in `[section]` (bare lines and key = value lines),
 * in file order, into `out`. Stores at most `max_out` pointers.
 * Returns how many were stored; 0 if the section is missing or empty.
 * Section names are compared exactly (case-sensitive).
 */
int ini_get_section(const char *section, const char *out[], int max_out);

/* Number of entries currently loaded. */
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
