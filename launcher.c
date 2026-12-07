#include "launcher.h"
#include "autoloader.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <limits.h>   /* PATH_MAX */
#include <errno.h>
#include <dirent.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <stdbool.h>
#include <unistd.h>

static const unsigned char ELF_MAGIC[4] = { 0x7f, 'E', 'L', 'F' };

#define SCE_USER_SERVICE_MAX_LOGIN_USERS 4
#define SCE_USER_SERVICE_USER_ID_INVALID -1

typedef struct app_launch_ctx {
  uint32_t structsize;
  uint32_t user_id;
  uint32_t app_opt;
  uint64_t crash_report;
  uint32_t check_flag;
} app_launch_ctx_t;

typedef struct user_service_init_params {
	uint32_t priority;
} user_service_init_params_t;

typedef struct padData {
    uint32_t buttons;
    uint8_t  leftStick[2];
    uint8_t  rightStick[2];
    uint8_t  analogButtons[2];
    uint8_t  padding[2];
    float    orientation[4];
    float    acceleration[3];
    float    angularVelocity[3];
    uint8_t  touchData[0x18];
    bool     connected;
    uint8_t  reserved[7];
} padData_t;

int sceUserServiceInitialize(user_service_init_params_t *params);
int sceUserServiceTerminate(void);
int sceUserServiceGetInitialUser(int32_t *userId);
int sceUserServiceGetForegroundUser(int32_t *userId);
int sceSystemServiceLaunchApp(const char* title_id, const char** argv, app_launch_ctx_t* ctx);
/* -----------------------------------------------------------------------
 * Internal: open a TCP connection to 127.0.0.1:ELFLDR_PORT
 * Returns the connected socket fd on success, -1 on failure.
 * ----------------------------------------------------------------------- */
static int connect_to_elfldr(void) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        printf("[autoloader] launcher: socket() failed\n");
        fflush(stdout);
        return -1;
    }

    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(ELFLDR_PORT);
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        return -1;
    }

    return sock;
}

/* -----------------------------------------------------------------------
 * Internal: stream 'len' bytes from 'data' to 'sock'
 * Returns 0 on success, -1 on error.
 * ----------------------------------------------------------------------- */
static int stream_bytes(int sock, const uint8_t *data, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        ssize_t sent = send(sock, data + offset, len - offset, 0);
        if (sent <= 0) {
            printf("[autoloader] launcher: send() failed after %zu bytes\n", offset);
            fflush(stdout);
            return -1;
        }
        offset += (size_t)sent;
    }
    return 0;
}

/* -----------------------------------------------------------------------
 * wait_for_elfldr
 * ----------------------------------------------------------------------- */
int wait_for_elfldr(void) {
    printf("[autoloader] Waiting for elfldr on port %d...\n", ELFLDR_PORT);
    fflush(stdout);

    for (int i = 0; i < ELFLDR_WAIT_RETRIES; i++) {
        int sock = connect_to_elfldr();
        if (sock >= 0) {
            close(sock);
            printf("[autoloader] elfldr ready (attempt %d)\n", i + 1);
            fflush(stdout);
            return 0;
        }
        usleep(ELFLDR_WAIT_DELAY_US);
    }

    printf("[autoloader] elfldr did not become ready in time\n");
    fflush(stdout);
    return -1;
}

/* Read exactly n bytes unless EOF/error. Returns bytes read, or -1. */
static ssize_t read_full(int fd, void *buf, size_t n)
{
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, (char *)buf + got, n - got);
        if (r == 0) break;                 /* EOF: file too short */
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        got += (size_t)r;
    }
    return (ssize_t)got;
}

static size_t norm_len(const char *s)
{
    size_t n = strcspn(s, "@");
    while (n > 1 && s[n - 1] == '/')
        n--;
    return n;
}

static bool path_matches(const char *path, const char *target)
{
    size_t a = norm_len(path), b = norm_len(target);
    return a == b && strncmp(path, target, a) == 0;
}

/* Look in dirpath for an entry matching `name` after normalizing
 * ("foo@1.2.3" matches "foo" or "foo/"). On success writes the full path
 * to out and returns 0; otherwise returns -1 with errno set. */
int find_entry(const char *dirpath, const char *name, char *out, size_t outsz)
{
    DIR *dir = opendir(dirpath);
    if (!dir)
        return -1;

    struct dirent *ent;
    int rc = -1;
    errno = 0;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (!path_matches(ent->d_name, name))
            continue;

        size_t dl = strlen(dirpath);
        const char *sep = (dl && dirpath[dl - 1] == '/') ? "" : "/";
        int n = snprintf(out, outsz, "%s%s%s", dirpath, sep, ent->d_name);
        if (n < 0 || (size_t)n >= outsz)
            errno = ENAMETOOLONG;
        else
            rc = 0;
        break;
    }
    if (rc != 0 && ent == NULL && errno == 0)
        errno = ENOENT;                 /* end of listing, no match */

    int saved = errno;
    closedir(dir);
    errno = saved;
    return rc;
}
static int is_elf(int dfd, const char *name)
{
    /* O_NONBLOCK so a FIFO in the directory can't hang us on open(). */
    int fd = openat(dfd, name, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;

    struct stat st;
    int result = 0;

    if (fstat(fd, &st) < 0) {
        result = -1;
    } else if (S_ISREG(st.st_mode)) {
        unsigned char hdr[4];
        ssize_t n = read_full(fd, hdr, sizeof hdr);
        if (n < 0)
            result = -1;
        else if (n == (ssize_t)sizeof hdr && memcmp(hdr, ELF_MAGIC, 4) == 0)
            result = 1;
    }

    int saved = errno;   /* don't let close() clobber the error we report */
    close(fd);
    errno = saved;
    return result;
}
/* -----------------------------------------------------------------------
 * launch_elf_from_file
 * ----------------------------------------------------------------------- */
int launch_elf_from_file(const char *path, const char *elf_name) {
    char found[PATH_MAX];
    found[0] = '\0';

    if (find_entry(path, elf_name, found, sizeof found) != 0)
        return -1;

    DIR *dir = opendir(found);
    if (!dir) {
        printf("[autoloader] launch_file: opendir() failed for: %s\n", found);
        fflush(stdout);
        return -1;
    }
    int dfd = dirfd(dir);

    char elf_path[PATH_MAX];
    elf_path[0] = '\0';

    /* avoid "dir//file" if path already ends in '/' */
    size_t plen = strlen(found);
    const char *sep = (plen > 0 && found[plen - 1] == '/') ? "" : "/";

    for (;;) {
        errno = 0;
        struct dirent *ent = readdir(dir);
        if (ent == NULL) {
            if (errno != 0)
                fprintf(stderr, "readdir %s: %s\n", found, strerror(errno));
            break;
        }

        const char *name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            continue;

        int r = is_elf(dfd, name);
        if (r < 0) {
            fprintf(stderr, "%s%s%s: %s\n", found, sep, name, strerror(errno));
            continue;
        }
        if (r == 0)
            continue;

        int n = snprintf(elf_path, sizeof elf_path, "%s%s%s", found, sep, name);
        if (n < 0 || (size_t)n >= sizeof elf_path) {
            fprintf(stderr, "[autoloader] path too long: %s%s%s\n", found, sep, name);
            elf_path[0] = '\0';
            return -1;
        }
        break;                      /* use the first ELF found */
    }

    closedir(dir);                  /* ent/name are invalid from here on */

    if (elf_path[0] == '\0') {
        printf("[autoloader] launch_file: no ELF found in: %s\n", found);
        fflush(stdout);
        return -1;
    }

    printf("[autoloader] Launching ELF from file: %s\n", elf_path);
    fflush(stdout);

    int fd = open(elf_path, O_RDONLY);
    if (fd < 0) {
        printf("[autoloader] launch_file: open() failed for: %s (%s)\n",
               elf_path, strerror(errno));
        fflush(stdout);
        return -1;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        printf("[autoloader] launch_file: fstat() failed\n");
        fflush(stdout);
        close(fd);
        return -1;
    }

    int sock = connect_to_elfldr();
    if (sock < 0) {
        printf("[autoloader] launch_file: could not connect to elfldr\n");
        fflush(stdout);
        close(fd);
        return -1;
    }

    /* Stream file in chunks */
    uint8_t buf[8192];
    ssize_t n;
    size_t total = 0;
    int error = 0;

    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        if (stream_bytes(sock, buf, (size_t)n) != 0) {
            error = 1;
            break;
        }
        total += (size_t)n;
    }

    if (n < 0) {
        printf("[autoloader] launch_file: read() error\n");
        fflush(stdout);
        error = 1;
    }

    printf("[autoloader] launch_file: sent %zu bytes%s\n",
           total, error ? " (with errors)" : "");
    fflush(stdout);

    close(sock);
    close(fd);
    return error ? -1 : 0;
}

/* -----------------------------------------------------------------------
 * launch_elf_from_memory
 * ----------------------------------------------------------------------- */
int launch_elf_from_memory(const uint8_t *data, size_t len) {
    printf("[autoloader] Launching ELF from memory (%zu bytes)\n", len);
    fflush(stdout);

    int sock = connect_to_elfldr();
    if (sock < 0) {
        printf("[autoloader] launch_mem: could not connect to elfldr\n");
        fflush(stdout);
        return -1;
    }

    int ret = stream_bytes(sock, data, len);
    close(sock);

    if (ret == 0) {
        printf("[autoloader] launch_mem: sent %zu bytes OK\n", len);
    } else {
        printf("[autoloader] launch_mem: send failed\n");
    }
    fflush(stdout);

    return ret;
}
int launchBigApp(const char* title_id) {

  user_service_init_params_t params = {.priority = 700};

  if (sceUserServiceInitialize(&params) < 0) {
    printf("[!] Failed to call sceUserServiceInitialize()!\n");
    return -1;
  }
    int32_t userId = -1;
    if (sceUserServiceGetInitialUser(&userId) < 0 || userId <= 0) {
        sceUserServiceGetForegroundUser(&userId);
    }

  app_launch_ctx_t ctx = {0};
  ctx.structsize = sizeof(app_launch_ctx_t);
  ctx.user_id = userId;
  ctx.app_opt = 0; // Default options
  ctx.crash_report = 0; // No crash report
  ctx.check_flag = 0; // No special checks

  if (sceSystemServiceLaunchApp(title_id, NULL, &ctx) == -1) {
    printf("[!] Failed to launch app with title ID: %s\n", title_id);
    return -3;
  }

  printf("[+] Successfully launched app with title ID: %s\n", title_id);
  sceUserServiceTerminate();
  return 0;
}
