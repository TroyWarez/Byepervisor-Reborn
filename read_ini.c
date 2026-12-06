/*
 * ini_read.c - read a value from an .ini file and compare it with a string
 *
 * Build:  gcc -Wall -Wextra -o ini_read ini_read.c
 * Run:    ./ini_read config.ini
 */

#include <stdio.h>
#include <string.h>
#include <ctype.h>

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

/*
 * Look up `key` inside `[section]` of the .ini file at `path`.
 * Copies the value into `out` (at most out_size - 1 chars).
 * Returns 1 if found, 0 if not found or the file could not be opened.
 */
int get_ini_value(const char *path, const char *section, const char *key,
                  char *out, size_t out_size)
{
    FILE *fp = fopen(path, "r");
    char line[1024];
    int in_section = 0;

    if (fp == NULL)
        return 0;

    while (fgets(line, sizeof line, fp) != NULL) {
        char *p = trim(line);

        /* Skip blank lines and comments */
        if (*p == '\0' || *p == ';' || *p == '#')
            continue;

        /* Section header: [name] */
        if (*p == '[') {
            char *close = strchr(p, ']');
            if (close != NULL) {
                *close = '\0';
                in_section = (strcmp(trim(p + 1), section) == 0);
            }
            continue;
        }

        if (!in_section)
            continue;

        /* key = value */
        char *eq = strchr(p, '=');
        if (eq == NULL)
            continue;

        *eq = '\0';
        if (strcmp(trim(p), key) == 0) {
            char *value = unquote(trim(eq + 1));
            snprintf(out, out_size, "%s", value);
            fclose(fp);
            return 1;
        }
    }

    fclose(fp);
    return 0;
}

int main(int argc, char *argv[])
{
    const char *file = (argc > 1) ? argv[1] : "config.ini";
    char mode[256];
    char app_ver[256];
    char deploy_ver[256];

    /* 1. Compare a value with a fixed string */
    if (!get_ini_value(file, "deploy", "mode", mode, sizeof mode)) {
        fprintf(stderr, "Key [deploy] mode not found in %s\n", file);
        return 1;
    }

    if (strcmp(mode, "production") == 0)
        printf("Running in production\n");
    else
        printf("Mode is: %s\n", mode);

    /* 2. Compare two keys with each other */
    if (get_ini_value(file, "app", "version", app_ver, sizeof app_ver) &&
        get_ini_value(file, "deploy", "version", deploy_ver, sizeof deploy_ver)) {

        if (strcmp(app_ver, deploy_ver) == 0)
            printf("Versions match (%s)\n", app_ver);
        else
            printf("Mismatch: %s vs %s\n", app_ver, deploy_ver);
    }

    return 0;
}