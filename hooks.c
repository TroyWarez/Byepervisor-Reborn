/*
 * plugin_data.c - load GoldHEN plugins.ini into a static global buffer
 *
 * Every plugin line becomes one struct plugin_data entry holding its
 * game ID (the [section] name) and its path (sized with MAX_PATH).
 *
 * Needs ini.h and the ini functions from ini_read.c.
 */

#include <stdio.h>
#include <string.h>
#include <ps5/kernel.h>
#include <sys/syscall.h>
#include <sys/sysent.h>
#include "ini.h"
#include "hooks.h"
#include "util.h"

static struct sysent* sysents_ps4;
static int (*sys_dynlib_load_prx)(void *param_1, void *param_2);
static int (*sys_dynlib_dlsym)(void *param_1, void *param_2);
#ifndef GOLDHEN_PLUGIN_INI_FILE_PATH
#define GOLDHEN_PLUGIN_INI_FILE_PATH "/data/GoldHEN/plugins.ini"
#endif

#ifndef MAX_PATH
#define MAX_PATH 260            /* path length, including '\0' */
#endif

#ifndef MAX_GAME_ID
#define MAX_GAME_ID 16          /* "CUSA02084" is 9 chars, "default" is 7 */
#endif

#ifndef MAX_PLUGINS
#define MAX_PLUGINS 128         /* total plugin lines across all game IDs */
#endif

struct plugin_data {
    char game_id[MAX_GAME_ID];  /* "default", "CUSA02084", ... */
    char path[MAX_PATH];        /* "/data/GoldHEN/plugins/RB4DX-Plugin.prx" */
};

/* Static global buffer: every plugin entry from plugins.ini, in file order */
static struct plugin_data g_plugins[MAX_PLUGINS];
static int g_plugin_count = 0;
extern uint64_t g_sysents_PS4;
/*
 * Read plugins.ini into g_plugins.
 * Returns 0 on success, -1 if the file can't be read or parsed.
 */
int load_plugin_data(void)
{
    int n;
    int i;

    g_plugin_count = 0;

    /* Read the whole file into the ini table, once */
    n = ini_load(GOLDHEN_PLUGIN_INI_FILE_PATH);
    if (n < 0) {
        fprintf(stderr, "%s: %s", GOLDHEN_PLUGIN_INI_FILE_PATH, ini_strerror(n));
        if (ini_error_line() > 0)
            fprintf(stderr, " (line %d)", ini_error_line());
        fputc('\n', stderr);
        return -1;
    }

    /* Copy each plugin line into the static buffer */
    for (i = 0; i < ini_count(); i++) {
        const ini_entry *e = ini_entry_at(i);
        struct plugin_data *p;

        /* Only bare lines are plugin paths; skip any "key = value" lines */
        if (e->key[0] != '\0')
            continue;

        if (strlen(e->section) >= MAX_GAME_ID) {
            fprintf(stderr, "Skipping [%s]: game ID longer than %d chars\n",
                    e->section, MAX_GAME_ID - 1);
            continue;
        }
        if (strlen(e->value) >= MAX_PATH) {
            fprintf(stderr, "Skipping %s: path longer than %d chars\n",
                    e->value, MAX_PATH - 1);
            continue;
        }
        if (g_plugin_count >= MAX_PLUGINS) {
            fprintf(stderr, "Too many plugins, only the first %d were loaded "
                    "(raise MAX_PLUGINS)\n", MAX_PLUGINS);
            break;
        }

        p = &g_plugins[g_plugin_count++];
        strcpy(p->game_id, e->section);   /* lengths checked above */
        strcpy(p->path, e->value);
    }

    printf("Loaded %d plugins from %s\n\n", g_plugin_count,
           GOLDHEN_PLUGIN_INI_FILE_PATH);

    /* List every game ID and plugin path */
    for (i = 0; i < g_plugin_count; i++)
        printf("  [%s] %s\n", g_plugins[i].game_id, g_plugins[i].path);
    printf("\n");

    return 0;
}

/*
 * Collect the plugin paths for one game ID ("default", "CUSA02084", ...)
 * into `out`, storing at most `max_out` pointers.
 * Returns how many were found (0 if the game ID isn't in the file).
 * The pointers stay valid until load_plugin_data() is called again.
 */
int get_plugins_for_game(const char *game_id, const char *out[], int max_out)
{
    int i;
    int n = 0;

    for (i = 0; i < g_plugin_count && n < max_out; i++) {
        if (strcmp(g_plugins[i].game_id, game_id) == 0)
            out[n++] = g_plugins[i].path;
    }
    return n;
}

int sys_sdk_cmd(struct thread *td, struct sys_sdk_cmd_args *uap)
{
    int r = 0;
    switch (uap->cmd) {
    case GOLDHEN_SDK_CMD_VERSION:
        td->td_retval[0] = GOLDHEN_SDK_VERSION;
    case GOLDHEN_SDK_CMD_KLOG:
        td->td_retval[0] = 0;
    case GOLDHEN_SDK_CMD_JAILBREAK:
        td->td_retval[0] = 0;
    case GOLDHEN_SDK_CMD_UNJAILBREAK:
        td->td_retval[0] = 0;
    case GOLDHEN_SDK_CMD_PROCESS_INFO:
        td->td_retval[0] = 0;
    case GOLDHEN_SDK_CMD_PROCESS_RW:
        td->td_retval[0] = 0;
    case GOLDHEN_SDK_CMD_PROCESS_PRX_LOAD:
        td->td_retval[0] = sys_dynlib_load_prx(uap->data, NULL);
    case GOLDHEN_SDK_CMD_PROCESS_PRX_UNLOAD:
        td->td_retval[0] = 0;
    default:
        r = 1;
        break;
    }
  td->td_retval[0] = r;
  return r;
}
static void install_syscall(uint32_t n, void *func) {
      struct sysent *p = &sysents_ps4[n];
      struct sysent zeroFil;
      memset(&zeroFil, '\0', sizeof(struct sysent));
      kwrite((uint64_t)p, &zeroFil, sizeof(struct sysent));
      kwrite32((uint64_t)&p->sy_narg, 8);
      kwrite64((uint64_t)&p->sy_call, (uint64_t)func);
      kwrite32((uint64_t)&p->sy_thrcnt, 1);
}
void install_syscall_hooks(void) {

//    if (load_plugin_data() < 0) {
//        printf("[!] Failed to load plugin data from %s\n", GOLDHEN_PLUGIN_INI_FILE_PATH);
//        return -1;
//    }
    if (g_sysents_PS4 == 0) {
        printf("[!] g_sysents_PS4 is NULL, cannot install syscall hooks\n");
        return;
    }
    sysents_ps4 = (struct sysent *)g_sysents_PS4;
    sys_dynlib_dlsym = (void*)&sysents_ps4[591].sy_call;
    sys_dynlib_load_prx = (void*)&sysents_ps4[594].sy_call;

    printf("[+] g_sysents_PS4.sy_call[594] = %p\n", sys_dynlib_load_prx);
    if (sys_dynlib_load_prx && sys_dynlib_dlsym) {
     install_syscall(500, sys_sdk_cmd);
     printf("[+] Failed to install syscall hooks for SYS_dynlib_load_prx and SYS_dynlib_dlsym\n");
    }
    printf("[+] Installed syscall hooks for SYS_dynlib_load_prx and SYS_dynlib_dlsym\n");
}