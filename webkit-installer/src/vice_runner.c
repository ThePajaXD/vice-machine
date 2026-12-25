/*
 * Vice Machine Profile Runner (vice_runner.elf)
 * Author: @ThePajaXD (MIT License)
 *
 * Native PS5 ELF that executes a selected /data/vice_machine/profiles/*.txt
 * chain sequentially from /data/vice_machine/payloads/, enforces the native
 * RAM-only Anti-Double-kstuff Guard (sysctl process scan + loopback port check),
 * respects per-profile `# @no-auto-launch` directives, and launches GTA VI
 * (PPSA38500) on GTA VI profiles once complete.
 */

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include "vicemachine.h"

#define VMCH_ELFLDR_PORT 9021
#define VMCH_FTP_PORT 2121
#define VMCH_SLOT_PREFIX "VMCH_PROFILE_SLOT:"
#define VMCH_SLOT_LEN 128

/* Patchable in-memory slot filled by frontend/launcher/app.js before handoff. */
__attribute__((used)) volatile char vmch_profile_slot[VMCH_SLOT_LEN] =
    VMCH_SLOT_PREFIX "DEFAULT";

typedef struct {
    uint32_t size;
    int32_t  user_id;
    uint32_t app_opt;
    uint64_t crash_report;
    uint32_t check_flag;
} LncAppParam;

extern int sceKernelSendNotificationRequest(int device, notify_request_t *request,
                                            size_t size, int unused);
extern int sceUserServiceInitialize(void *);
extern int sceUserServiceGetForegroundUser(int *);
extern int sceLncUtilInitialize(void);
extern int sceLncUtilTerminate(void);
extern uint32_t sceLncUtilLaunchApp(const char *title_id, const char *argv[], LncAppParam *param);

static void vmch_notify(const char *fmt, ...) {
    notify_request_t req;
    va_list args;

    memset(&req, 0, sizeof(req));
    va_start(args, fmt);
    vsnprintf(req.message, sizeof(req.message), fmt, args);
    va_end(args);

    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static int str_ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int str_icontains(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0])
        return 0;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen)
            return 1;
    }
    return 0;
}

static int tcp_port_open(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 0;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int ok = (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    close(fd);
    return ok;
}

/* RAM-only KERN_PROC_ALL scan (resets automatically on cold boot; does not
 * depend on /tmp, which does not exist on Orbis OS). */
static int has_active_session_process(void) {
    int mib[4] = {1, 14, 8, 0};
    pid_t mypid = getpid();
    size_t buf_size = 0;
    if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) != 0 || buf_size == 0)
        return 0;

    uint8_t *buf = malloc(buf_size);
    if (!buf)
        return 0;

    int found = 0;
    if (sysctl(mib, 4, buf, &buf_size, NULL, 0) == 0) {
        for (uint8_t *ptr = buf; ptr + 448 < (buf + buf_size);) {
            int ki_structsize = *(int *)ptr;
            if (ki_structsize <= 0)
                break;
            pid_t ki_pid = *(pid_t *)&ptr[72];
            char *ki_tdname = (char *)&ptr[447];
            ptr += ki_structsize;

            if (ki_pid == mypid)
                continue;
            if (str_icontains(ki_tdname, "ftpsrv") ||
                str_icontains(ki_tdname, "kstuff") ||
                str_icontains(ki_tdname, "onionhen") ||
                str_icontains(ki_tdname, "pldmgr")) {
                found = 1;
                break;
            }
        }
    }

    free(buf);
    return found;
}

static int is_warm_session(void) {
    if (tcp_port_open(VMCH_FTP_PORT))
        return 1;
    if (has_active_session_process())
        return 1;
    return 0;
}

static int is_safe_filename(const char *name) {
    if (!name || !name[0])
        return 0;
    if (strstr(name, "..") != NULL)
        return 0;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\')
            return 0;
    }
    return 1;
}

static int extract_json_string(const char *json, const char *key, char *out, size_t out_len) {
    char pattern[96];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p)
        return 0;
    p = strchr(p + strlen(pattern), ':');
    if (!p)
        return 0;
    p++;
    while (*p && isspace((unsigned char)*p))
        p++;
    if (*p != '"')
        return 0;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_len) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static int extract_json_int(const char *json, const char *key, int fallback) {
    char pattern[96];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p)
        return fallback;
    p = strchr(p + strlen(pattern), ':');
    if (!p)
        return fallback;
    p++;
    while (*p && isspace((unsigned char)*p))
        p++;
    if (!isdigit((unsigned char)*p))
        return fallback;
    return atoi(p);
}

static void load_config(char *default_profile, size_t prof_len,
                        char *launch_title, size_t title_len,
                        int *launch_delay_sec) {
    snprintf(default_profile, prof_len, "01_vicefx_fsr4_lite.txt");
    snprintf(launch_title, title_len, "PPSA38500");
    *launch_delay_sec = 2;

    char cfg_path[256];
    snprintf(cfg_path, sizeof(cfg_path), "%s/config.json", VMCH_DATA_DIR);
    FILE *f = fopen(cfg_path, "rb");
    if (!f)
        return;

    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    char tmp[128];
    if (extract_json_string(buf, "default_profile", tmp, sizeof(tmp)) && is_safe_filename(tmp)) {
        snprintf(default_profile, prof_len, "%s", tmp);
    }
    if (extract_json_string(buf, "auto_launch_title", tmp, sizeof(tmp))) {
        snprintf(launch_title, title_len, "%s", tmp);
    }
    int delay = extract_json_int(buf, "auto_launch_delay_sec", *launch_delay_sec);
    if (delay >= 0 && delay <= 30) {
        *launch_delay_sec = delay;
    }
}

static int send_elf_file(const char *filepath) {
    FILE *f = fopen(filepath, "rb");
    if (!f)
        return -1;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    long size = ftell(f);
    if (size < 64 || size > 64 * 1024 * 1024) {
        fclose(f);
        return -2;
    }
    rewind(f);

    uint8_t *buf = malloc((size_t)size);
    if (!buf) {
        fclose(f);
        return -3;
    }
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return -4;
    }
    fclose(f);

    if (buf[0] != 0x7f || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F') {
        free(buf);
        return -5;
    }

    int fd = -1;
    for (int attempt = 0; attempt < 25; attempt++) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) {
            usleep(200000);
            continue;
        }
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(VMCH_ELFLDR_PORT);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0)
            break;
        close(fd);
        fd = -1;
        usleep(200000);
    }

    if (fd < 0) {
        free(buf);
        return -6;
    }

    size_t sent = 0;
    int rc = 0;
    while (sent < (size_t)size) {
        ssize_t w = send(fd, buf + sent, (size_t)size - sent, 0);
        if (w <= 0) {
            if (w < 0 && errno == EINTR)
                continue;
            rc = -7;
            break;
        }
        sent += (size_t)w;
    }

    close(fd);
    free(buf);
    return rc;
}

static void launch_title_uri(const char *title_id) {
    if (!title_id || !title_id[0])
        return;

    int user_prio = 256;
    sceUserServiceInitialize(&user_prio);

    int uid = 0;
    if (sceUserServiceGetForegroundUser(&uid) != 0 || uid <= 0) {
        uid = -1;
    }

    LncAppParam param;
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.user_id = uid;
    param.app_opt = 0;
    param.crash_report = 0;
    param.check_flag = 0;

    sceLncUtilInitialize();
    uint32_t app_id = sceLncUtilLaunchApp(title_id, NULL, &param);
    sceLncUtilTerminate();

    if ((int32_t)app_id <= 0) {
        vmch_notify("Vice Machine: no se pudo abrir %s (0x%08x)", title_id, app_id);
    }
}

static void trim_line(char *s) {
    char *start = s;
    while (*start && isspace((unsigned char)*start))
        start++;
    if (start != s)
        memmove(s, start, strlen(start) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
}

static void read_slot_value(char *out, size_t out_len) {
    char raw[VMCH_SLOT_LEN + 1];
    for (size_t i = 0; i < VMCH_SLOT_LEN; i++) {
        raw[i] = vmch_profile_slot[i];
    }
    raw[VMCH_SLOT_LEN] = '\0';
    size_t prefix_len = strlen(VMCH_SLOT_PREFIX);
    if (strncmp(raw, VMCH_SLOT_PREFIX, prefix_len) == 0) {
        snprintf(out, out_len, "%s", raw + prefix_len);
    } else {
        snprintf(out, out_len, "DEFAULT");
    }
}

int main(void) {
    char default_profile[128];
    char launch_title[64];
    int launch_delay_sec = 2;
    load_config(default_profile, sizeof(default_profile),
                launch_title, sizeof(launch_title),
                &launch_delay_sec);

    char slot_val[96];
    read_slot_value(slot_val, sizeof(slot_val));

    int warm = is_warm_session();

    /* On-demand warm-boot actions */
    if (strcmp(slot_val, "ACTION:LEONIDA") == 0) {
        char path[256];
        snprintf(path, sizeof(path), "%s/payloads/LeonidaLoader_v0.7.1.elf", VMCH_DATA_DIR);
        if (send_elf_file(path) == 0) {
            vmch_notify("Vice Machine: Leonida v0.7.1 lanzado");
            return 0;
        }
        vmch_notify("Vice Machine: falta LeonidaLoader_v0.7.1.elf en %s/payloads/", VMCH_DATA_DIR);
        return 1;
    }

    if (strcmp(slot_val, "ACTION:LAUNCH_GAME") == 0) {
        launch_title_uri(launch_title);
        return 0;
    }

    /* Native RAM-only Anti-Double-kstuff Guard */
    if (warm) {
        vmch_notify("Vice Machine: sesion activa — kstuff/OnionHEN bloqueados");
        return 0;
    }

    const char *profile_name = default_profile;
    if (strcmp(slot_val, "DEFAULT") != 0 && is_safe_filename(slot_val)) {
        profile_name = slot_val;
    }

    char profile_path[256];
    snprintf(profile_path, sizeof(profile_path), "%s/profiles/%s", VMCH_DATA_DIR, profile_name);
    FILE *pf = fopen(profile_path, "r");
    if (!pf) {
        vmch_notify("Vice Machine: perfil no encontrado\n%s", profile_path);
        return 1;
    }

    vmch_notify("Vice Machine Beta: ejecutando %s", profile_name);

    char line[256];
    int ok_count = 0;
    int fail_count = 0;
    int no_auto_launch = 0;
    int kstuff_sent = 0;
    while (fgets(line, sizeof(line), pf) != NULL) {
        trim_line(line);
        if (!line[0])
            continue;
        if (line[0] == '#') {
            if (strstr(line, "@no-auto-launch") != NULL)
                no_auto_launch = 1;
            continue;
        }

        if (line[0] == '!') {
            int ms = atoi(line + 1);
            if (ms > 0 && ms <= 60000) {
                usleep((useconds_t)ms * 1000u);
            }
            continue;
        }

        if (!is_safe_filename(line))
            continue;

        /* Prevent duplicate kstuff.elf inside a single profile without blocking
         * subsequent daemons (OnionHEN.elf, ps5debug-NG.elf, pldmgr.elf). */
        if (kstuff_sent && str_ieq(line, "kstuff.elf"))
            continue;

        char elf_path[320];
        snprintf(elf_path, sizeof(elf_path), "%s/payloads/%s", VMCH_DATA_DIR, line);
        if (send_elf_file(elf_path) == 0) {
            ok_count++;
            if (str_ieq(line, "kstuff.elf")) {
                kstuff_sent = 1;
            }
        } else {
            fail_count++;
        }
    }
    fclose(pf);

    if (fail_count == 0) {
        if (!no_auto_launch && launch_title[0]) {
            vmch_notify("Vice Machine listo (%d payloads)\nAbriendo %s...", ok_count, launch_title);
        } else {
            vmch_notify("Vice Machine listo (%d payloads)\nOrbis OS operativo", ok_count);
        }
    } else {
        vmch_notify("Vice Machine: %d OK, %d omitidos/error", ok_count, fail_count);
    }

    if (!no_auto_launch && launch_title[0]) {
        if (launch_delay_sec > 0)
            sleep((unsigned int)launch_delay_sec);
        launch_title_uri(launch_title);
    }

    return fail_count == 0 ? 0 : 1;
}
