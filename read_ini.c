/*
 * ini_read.c - load an entire .ini file into static memory (no malloc)
 *
 * Handles both "key = value" lines and bare lines (like the plugin
 * paths in a GoldHEN plugins.ini). Needs ini.h in the same folder.
 *
 * Build:  gcc -Wall -Wextra -o ini_read ini_read.c
 * Run:    ./ini_read plugins.ini CUSA02084
 */

#include "ini.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* Longest line we accept: a full key and value plus " = " and quotes. */
#define INI_MAX_LINE (INI_MAX_KEY + INI_MAX_VALUE + 64)

/* ---- Static storage ------------------------------------------------- */
static ini_entry g_entries[INI_MAX_ENTRIES];
static int       g_count      = 0;
static int       g_error_line = 0;

/* ---- Helpers -------------------------------------------------------- */

/* Remove leading and trailing whitespace (including \r from Windows files).
 * Returns a pointer into the same buffer. */
static char *trim(char *s)
{
    char *end;

    while (isspace((unsigned char)*s))
        s++;

    if (*s == '\0')
        return s;

    end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end))
        end--;
    end[1] = '\0';

    return s;
}

/* Remove one pair of surrounding double quotes, if present. */
static char *unquote(char *s)
{
    size_t len = strlen(s);

    if (len >= 2 && s[0] == '"' && s[len - 1] == '"') {
        s[len - 1] = '\0';
        s++;
    }
    return s;
}

/* Copy src into dst only if it fits completely.
 * Returns 1 on success, 0 if it would be truncated. */
static int copy_str(char *dst, size_t dst_size, const char *src)
{
    size_t len = strlen(src);

    if (len >= dst_size)
        return 0;

    memcpy(dst, src, len + 1);
    return 1;
}

static ini_entry *find_entry(const char *section, const char *key)
{
    int i;

    for (i = 0; i < g_count; i++) {
        if (strcmp(g_entries[i].section, section) == 0 &&
            strcmp(g_entries[i].key, key) == 0)
            return &g_entries[i];
    }
    return NULL;
}

/* ---- Public API ----------------------------------------------------- */

int ini_load(const char *path)
{
    FILE *fp;
    char line[INI_MAX_LINE];
    char section[INI_MAX_SECTION] = "";
    int line_no = 0;
    int err = 0;

    g_count = 0;
    g_error_line = 0;

    fp = fopen(path, "r");
    if (fp == NULL)
        return INI_ERR_OPEN;

    while (fgets(line, sizeof line, fp) != NULL) {
        size_t len = strlen(line);
        char *p;

        line_no++;

        /* Line filled the whole buffer without a newline: it's too long,
         * unless the very next char is the newline or end of file. */
        if (len == sizeof line - 1 && line[len - 1] != '\n') {
            int c = fgetc(fp);
            if (c != EOF && c != '\n') {
                err = INI_ERR_TOO_LONG;
                goto fail;
            }
        }

        p = line;

        /* Skip a UTF-8 BOM (some Windows editors add one) */
        if (line_no == 1 && memcmp(p, "\xEF\xBB\xBF", 3) == 0)
            p += 3;

        p = trim(p);

        /* Blank line or comment */
        if (*p == '\0' || *p == ';' || *p == '#')
            continue;

        /* Section header: [name] */
        if (*p == '[') {
            char *close = strchr(p, ']');

            if (close == NULL) {
                err = INI_ERR_SYNTAX;
                goto fail;
            }
            *close = '\0';
            if (!copy_str(section, sizeof section, trim(p + 1))) {
                err = INI_ERR_TOO_LONG;
                goto fail;
            }
            continue;
        }

        /* "key = value" line, or a bare value line such as a plugin path */
        {
            char *eq = strchr(p, '=');
            char *key;
            char *value;
            ini_entry *e = NULL;

            if (eq != NULL) {
                *eq = '\0';
                key = trim(p);
                value = unquote(trim(eq + 1));

                if (*key == '\0') {          /* "= value" with no key */
                    err = INI_ERR_SYNTAX;
                    goto fail;
                }
            } else {
                key = "";                    /* bare line: no key */
                value = unquote(p);
            }

            if (strlen(key) >= INI_MAX_KEY || strlen(value) >= INI_MAX_VALUE) {
                err = INI_ERR_TOO_LONG;
                goto fail;
            }

            /* Same key again in the same section: overwrite (last wins).
             * Bare lines are always added, one entry per line. */
            if (*key != '\0')
                e = find_entry(section, key);

            if (e == NULL) {
                if (g_count >= INI_MAX_ENTRIES) {
                    err = INI_ERR_FULL;
                    goto fail;
                }
                e = &g_entries[g_count++];
                copy_str(e->section, sizeof e->section, section);
                copy_str(e->key, sizeof e->key, key);
            }
            copy_str(e->value, sizeof e->value, value);
        }
    }

    fclose(fp);
    return g_count;

fail:
    g_error_line = line_no;
    fclose(fp);
    return err;
}

const char *ini_get(const char *section, const char *key)
{
    const ini_entry *e;

    if (*key == '\0')       /* bare lines have no key: use ini_get_section() */
        return NULL;

    e = find_entry(section, key);
    return (e != NULL) ? e->value : NULL;
}

int ini_get_section(const char *section, const char *out[], int max_out)
{
    int i;
    int n = 0;

    for (i = 0; i < g_count && n < max_out; i++) {
        if (strcmp(g_entries[i].section, section) == 0)
            out[n++] = g_entries[i].value;
    }
    return n;
}

int ini_count(void)
{
    return g_count;
}

const ini_entry *ini_entry_at(int index)
{
    if (index < 0 || index >= g_count)
        return NULL;
    return &g_entries[index];
}

int ini_error_line(void)
{
    return g_error_line;
}

const char *ini_strerror(int err)
{
    switch (err) {
    case INI_ERR_OPEN:     return "cannot open file";
    case INI_ERR_SYNTAX:   return "syntax error";
    case INI_ERR_TOO_LONG: return "line, section, key or value too long";
    case INI_ERR_FULL:     return "too many entries (raise INI_MAX_ENTRIES)";
    default:               return (err >= 0) ? "no error" : "unknown error";
    }
}


/* ====================================================================
 * Example program: GoldHEN-style plugins.ini
 *
 * Lists every entry, then the plugins for [default] (all titles)
 * and for one title ID given on the command line.
 * ==================================================================== */

static void print_section(const char *section)
{
    const char *paths[INI_MAX_ENTRIES];
    int count = ini_get_section(section, paths, INI_MAX_ENTRIES);
    int i;

    if (count == 0) {
        printf("[%s] - no plugins\n", section);
        return;
    }

    printf("[%s] - %d plugin(s):\n", section, count);
    for (i = 0; i < count; i++)
        printf("  %s\n", paths[i]);
}