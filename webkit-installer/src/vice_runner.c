/*
 * Vice Machine Profile Runner (vice_runner.elf)
 * Author: @ThePajaXD (MIT License)
 *
 * Native PS5 ELF that executes a selected profile in /data/vice_machine/profiles/
 * sequentially from /data/vice_machine/payloads/, streams ELFs in fixed
 * 64 KiB chunks to elfldr (:9021) with timeouts/retries/half-close sync,
 * enforces the native RAM-only Anti-Double-kstuff Guard (sysctl process scan +
 * non-blocking loopback port check), writes a flushed/fsynced run log to
 * /data/vice_machine/last_run.log, respects `# @no-auto-launch`, and launches
 * GTA VI (PPSA38500) via sceLncUtilLaunchApp once complete.
 */

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <ps5/kernel.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "vicemachine.h"
#include "vmch_proc.h"

#define VMCH_ELFLDR_PORT 9021
#define VMCH_FTP_PORT 2121
#define VMCH_SLOT_PREFIX "VMCH_PROFILE_SLOT:"
#define VMCH_SLOT_LEN 128
#define VMCH_STREAM_CHUNK 65536
#define VMCH_MAX_ELF_SIZE (128UL * 1024UL * 1024UL)
#define VMCH_CONNECT_ATTEMPTS 24
#define VMCH_CONNECT_INTERVAL_US 250000
#define VMCH_CONNECT_TIMEOUT_MS 500
#define VMCH_PROBE_TIMEOUT_MS 300
#define VMCH_SND_TIMEOUT_SEC 10
#define VMCH_RCV_TIMEOUT_SEC 1
#define VMCH_DRAIN_TIMEOUT_MS 150
#define VMCH_RETRY_BACKOFF_US 1500000
#define VMCH_LOG_PATH VMCH_DATA_DIR "/last_run.log"
#define VMCH_VFX_STATUS_PATH "/data/viceFx/ps5-fg-status.txt"
#define VMCH_VFX_OK_PATH "/data/viceFx/ps5-framegen-logs/ps5-lsfg-ok.txt"
#define VMCH_PS5DEBUG_PORT 744

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* Patchable in-memory slot filled by frontend/launcher/app.js before handoff. */
__attribute__((used)) volatile char vmch_profile_slot[VMCH_SLOT_LEN] =
    VMCH_SLOT_PREFIX "DEFAULT";

/* Fixed 64 KiB streaming buffer (avoids 37+ MiB malloc OOM on OnionHEN.elf). */
static uint8_t g_stream_buf[VMCH_STREAM_CHUNK];
static FILE *g_log_fp = NULL;
static uint64_t g_start_ms = 0;
static time_t g_vfx_before_mtime = 0;
static time_t g_vfx_ok_before_mtime = 0;
static char g_vfx_before_snap[256] = {0};
static int g_vfx_snap_taken = 0;

typedef struct {
    uint32_t size;
    int32_t  user_id;
    uint32_t app_opt;
    uint64_t crash_report;
    uint32_t check_flag;
} LncAppParam;

typedef struct {
    unsigned int size;
    uint32_t user_id;
} SceShellUIUtilLaunchByUriParam;

extern int sceKernelSendNotificationRequest(int device, notify_request_t *request,
                                            size_t size, int unused);
extern int sceKernelLoadStartModule(const char *path, size_t args, const void *argp,
                                    uint32_t flags, const void *pOpt, int *pRes);
extern int sceUserServiceInitialize(void *);
extern int sceUserServiceGetForegroundUser(int *);
extern int sceUserServiceGetInitialUser(int *);
extern int sceLncUtilInitialize(void);
extern int sceLncUtilTerminate(void);
extern uint32_t sceLncUtilLaunchApp(const char *title_id, const char *argv[], LncAppParam *param);
extern int sceLncUtilGetAppIdOfRunningBigApp(void);
extern int sceSystemServiceGetAppIdOfRunningBigApp(void);
extern int sceSystemServiceKillApp(int app_id, int how, int reason, int core_dump);

static uint64_t mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static void run_log_open(void) {
    g_start_ms = mono_ms();
    g_log_fp = fopen(VMCH_LOG_PATH, "wb");
}

static void run_log_ex(int sync_disk, const char *fmt, ...) {
    if (!g_log_fp)
        return;
    uint64_t elapsed = mono_ms() - g_start_ms;
    fprintf(g_log_fp, "[+%llums] ", (unsigned long long)elapsed);
    va_list args;
    va_start(args, fmt);
    vfprintf(g_log_fp, fmt, args);
    va_end(args);
    fputc('\n', g_log_fp);
    fflush(g_log_fp);
    if (sync_disk) {
        fsync(fileno(g_log_fp));
    }
}

#define run_log(...) run_log_ex(1, __VA_ARGS__)
#define run_log_fast(...) run_log_ex(0, __VA_ARGS__)

static void run_log_close(void) {
    if (g_log_fp) {
        fflush(g_log_fp);
        fsync(fileno(g_log_fp));
        fclose(g_log_fp);
        g_log_fp = NULL;
    }
}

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

/* Matches kstuff.elf, kstuff-14xx.elf, kstuff-ng.elf, kstuff_*.elf (case-insensitive). */
static int is_kstuff_name(const char *name) {
    if (!name)
        return 0;
    size_t len = strlen(name);
    if (len < 10)
        return 0;
    if (!str_ieq(name + len - 4, ".elf"))
        return 0;
    const char *prefix = "kstuff";
    for (size_t i = 0; i < 6; i++) {
        if (tolower((unsigned char)name[i]) != prefix[i])
            return 0;
    }
    char next = name[6];
    return next == '.' || next == '-' || next == '_';
}

static int is_critical_elf(const char *name) {
    return str_ieq(name, "ftpsrv.elf") || is_kstuff_name(name) || str_ieq(name, "OnionHEN.elf");
}

static int is_leonida_loader_name(const char *name) {
    if (!name)
        return 0;
    size_t len = strlen(name);
    if (len < 17) /* LeonidaLoader.elf */
        return 0;
    if (!str_ieq(name + len - 4, ".elf"))
        return 0;
    const char *prefix = "leonidaloader";
    for (size_t i = 0; i < 13; i++) {
        if (tolower((unsigned char)name[i]) != prefix[i])
            return 0;
    }
    return 1;
}

static int validate_elf_header_file(const char *filepath) {
    FILE *f = fopen(filepath, "rb");
    if (!f)
        return -1;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < 64 || (unsigned long)st.st_size > VMCH_MAX_ELF_SIZE) {
        fclose(f);
        return -2;
    }
    uint8_t magic[7];
    size_t n = fread(magic, 1, sizeof(magic), f);
    fclose(f);
    if (n != sizeof(magic) ||
        magic[0] != 0x7f || magic[1] != 'E' || magic[2] != 'L' || magic[3] != 'F' ||
        magic[4] != 2 || magic[5] != 1 || magic[6] != 1) {
        return -2;
    }
    return 0;
}

static int is_safe_filename(const char *name);

/* Resolve Leonida loader ELF: prefer config.json 'leonida_elf', then auto-detect
 * newest LeonidaLoader*.elf in /data/vice_machine/payloads/. */
static int resolve_leonida_elf(const char *configured, char *out_name, size_t out_len) {
    char path[320];
    if (configured && configured[0] && is_safe_filename(configured)) {
        snprintf(path, sizeof(path), "%s/payloads/%s", VMCH_DATA_DIR, configured);
        if (validate_elf_header_file(path) == 0) {
            snprintf(out_name, out_len, "%s", configured);
            return 1;
        }
    }

    char dir_path[256];
    snprintf(dir_path, sizeof(dir_path), "%s/payloads", VMCH_DATA_DIR);
    DIR *dp = opendir(dir_path);
    if (!dp)
        return 0;

    char best[128] = {0};
    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        const char *name = ent->d_name;
        if (!is_safe_filename(name) || !is_leonida_loader_name(name))
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir_path, name);
        if (validate_elf_header_file(path) != 0)
            continue;
        if (!best[0] || strcmp(name, best) > 0) {
            snprintf(best, sizeof(best), "%s", name);
        }
    }
    closedir(dp);

    if (!best[0])
        return 0;
    snprintf(out_name, out_len, "%s", best);
    return 1;
}

static int connect_loopback_timeout(uint16_t port, int timeout_ms, int *out_errno) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        if (out_errno) *out_errno = errno;
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0) {
        if (errno != EINPROGRESS) {
            if (out_errno) *out_errno = errno;
            close(fd);
            return -1;
        }

        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;

        int pr;
        do {
            pr = poll(&pfd, 1, timeout_ms);
        } while (pr < 0 && errno == EINTR);

        if (pr <= 0) {
            if (out_errno) *out_errno = (pr == 0) ? ETIMEDOUT : errno;
            close(fd);
            return -1;
        }

        int so_err = 0;
        socklen_t so_len = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &so_len) < 0 || so_err != 0) {
            if (out_errno) *out_errno = (so_err != 0) ? so_err : errno;
            close(fd);
            return -1;
        }
    }

    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
    if (out_errno) *out_errno = 0;
    return fd;
}

static int tcp_port_open(uint16_t port) {
    int fd = connect_loopback_timeout(port, VMCH_PROBE_TIMEOUT_MS, NULL);
    if (fd < 0)
        return 0;
    close(fd);
    return 1;
}

/* RAM-only KERN_PROC_ALL scan (resets automatically on cold boot; does not
 * rely on transient filesystem markers). */
static int has_active_session_process(char *matched_out, size_t matched_len) {
    static const char *const session_procs[] = {
        "ftpsrv", "kstuff", "onionhen", "pldmgr", "ps5debug", "vicetuner", "vicefx"
    };
    return vmch_proc_find_any_substr(
        session_procs, sizeof(session_procs) / sizeof(session_procs[0]),
        matched_out, matched_len);
}

static int is_warm_session(char *reason_out, size_t reason_len) {
    if (tcp_port_open(VMCH_FTP_PORT)) {
        if (reason_out && reason_len > 0)
            snprintf(reason_out, reason_len, "port:%d", VMCH_FTP_PORT);
        return 1;
    }
    char proc_name[32] = {0};
    if (has_active_session_process(proc_name, sizeof(proc_name))) {
        if (reason_out && reason_len > 0)
            snprintf(reason_out, reason_len, "proc:%s", proc_name);
        return 1;
    }
    if (reason_out && reason_len > 0)
        snprintf(reason_out, reason_len, "cold");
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

static int is_safe_title_id(const char *tid) {
    if (!tid)
        return 0;
    size_t len = strlen(tid);
    if (len < 4 || len > 16)
        return 0;
    for (size_t i = 0; i < len; i++) {
        if (!isalnum((unsigned char)tid[i]))
            return 0;
    }
    return 1;
}

/* Strict whitelist for profile flag directives (# @mkdir / # @rmdir):
 * allows only a single leaf entry directly under /data/viceFx/,
 * /data/vicetuner/, or /data/vice_machine/. */
static int is_safe_flag_path(const char *path) {
    static const char *const prefixes[] = {
        "/data/viceFx/",
        "/data/vicetuner/",
        VMCH_DATA_DIR "/"
    };
    if (!path || !path[0])
        return 0;
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t plen = strlen(prefixes[i]);
        if (strncmp(path, prefixes[i], plen) == 0) {
            return is_safe_filename(path + plen);
        }
    }
    return 0;
}

static void snapshot_vfx_status(void);
static int wait_for_vicefx_ready(int timeout_sec);
static void launch_title_uri(const char *title_id);

static void handle_profile_directive(const char *line, int *no_auto_launch,
                                     int *launched_early, int *post_aborted,
                                     char *launch_title, size_t title_len) {
    const char *p = line + 1;
    while (*p && isspace((unsigned char)*p))
        p++;
    if (*p != '@')
        return;

    if (strncmp(p, "@no-auto-launch", 15) == 0 &&
        (p[15] == '\0' || isspace((unsigned char)p[15]))) {
        *no_auto_launch = 1;
        return;
    }

    if (strncmp(p, "@launch-now", 11) == 0 &&
        (p[11] == '\0' || isspace((unsigned char)p[11]))) {
        const char *arg = p + 11;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        if (*arg && is_safe_title_id(arg)) {
            snprintf(launch_title, title_len, "%s", arg);
        }
        if (!*launched_early && launch_title[0]) {
            snapshot_vfx_status();
            vmch_notify("Vice Machine: abriendo %s (esperando ViceFX)...", launch_title);
            launch_title_uri(launch_title);
            *launched_early = 1;
        }
        return;
    }

    if (strncmp(p, "@wait-vicefx", 12) == 0 &&
        (p[12] == '\0' || isspace((unsigned char)p[12]))) {
        const char *arg = p + 12;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        int sec = *arg ? atoi(arg) : 180;
        if (wait_for_vicefx_ready(sec) != 0) {
            vmch_notify("Vice Machine: timeout esperando ViceFX (post-launch omitido)");
            *post_aborted = 1;
        }
        return;
    }

    if (strncmp(p, "@launch", 7) == 0 && isspace((unsigned char)p[7])) {
        const char *arg = p + 7;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        if (is_safe_title_id(arg)) {
            snprintf(launch_title, title_len, "%s", arg);
            *no_auto_launch = 0;
            run_log("directive @launch %s", launch_title);
        }
        return;
    }

    if (strncmp(p, "@mkdir", 6) == 0 && isspace((unsigned char)p[6])) {
        const char *arg = p + 6;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        if (is_safe_flag_path(arg)) {
            int rc = mkdir(arg, 0777);
            int err = (rc == 0 || errno == EEXIST) ? 0 : errno;
            run_log_fast("directive @mkdir %s err=%d", arg, err);
        } else {
            run_log_fast("reject unsafe @mkdir %s", arg);
        }
        return;
    }

    if (strncmp(p, "@rmdir", 6) == 0 && isspace((unsigned char)p[6])) {
        const char *arg = p + 6;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        if (is_safe_flag_path(arg)) {
            int rc = rmdir(arg);
            int err = (rc == 0 || errno == ENOENT) ? 0 : errno;
            run_log_fast("directive @rmdir %s err=%d", arg, err);
        } else {
            run_log_fast("reject unsafe @rmdir %s", arg);
        }
        return;
    }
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
                        char *leonida_elf, size_t leonida_len,
                        int *launch_delay_sec) {
    snprintf(default_profile, prof_len, "01_vicefx_fsr4_lite.txt");
    snprintf(launch_title, title_len, "PPSA38500");
    snprintf(leonida_elf, leonida_len, "LeonidaLoader_v0.7.1.elf");
    *launch_delay_sec = 0;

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
    if (extract_json_string(buf, "auto_launch_title", tmp, sizeof(tmp)) && is_safe_title_id(tmp)) {
        snprintf(launch_title, title_len, "%s", tmp);
    }
    if (extract_json_string(buf, "leonida_elf", tmp, sizeof(tmp)) && is_safe_filename(tmp)) {
        snprintf(leonida_elf, leonida_len, "%s", tmp);
    }
    int delay = extract_json_int(buf, "auto_launch_delay_sec", *launch_delay_sec);
    if (delay >= 0 && delay <= 30) {
        *launch_delay_sec = delay;
    }
}

static void tune_elfldr_socket(int fd) {
    int one = 1;
#ifdef TCP_NODELAY
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#endif
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    int sndbuf = 256 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));

    struct timeval tv_snd;
    tv_snd.tv_sec = VMCH_SND_TIMEOUT_SEC;
    tv_snd.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv_snd, sizeof(tv_snd));

    struct timeval tv_rcv;
    tv_rcv.tv_sec = VMCH_RCV_TIMEOUT_SEC;
    tv_rcv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv_rcv, sizeof(tv_rcv));
}

static int send_all(int fd, const uint8_t *buf, size_t len, int *out_errno) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t w = send(fd, buf + sent, len - sent, MSG_NOSIGNAL);
        if (w <= 0) {
            if (w < 0 && errno == EINTR)
                continue;
            if (out_errno) *out_errno = (w < 0) ? errno : EPIPE;
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

static int send_elf_file_once(const char *filepath, size_t *out_bytes, int *out_errno) {
    if (out_bytes) *out_bytes = 0;
    if (out_errno) *out_errno = 0;

    FILE *f = fopen(filepath, "rb");
    if (!f) {
        if (out_errno) *out_errno = errno;
        return -1;
    }

    struct stat st;
    if (fstat(fileno(f), &st) != 0) {
        if (out_errno) *out_errno = errno;
        fclose(f);
        return -1;
    }
    if (st.st_size < 64 || (unsigned long)st.st_size > VMCH_MAX_ELF_SIZE) {
        fclose(f);
        return -2;
    }
    size_t expected_size = (size_t)st.st_size;

    /* Validate ELF magic from first 64 KiB chunk before opening a socket. */
    size_t first_n = fread(g_stream_buf, 1, VMCH_STREAM_CHUNK, f);
    if (first_n < 4) {
        if (out_errno) *out_errno = errno;
        fclose(f);
        return -4;
    }
    if (g_stream_buf[0] != 0x7f || g_stream_buf[1] != 'E' ||
        g_stream_buf[2] != 'L'  || g_stream_buf[3] != 'F') {
        fclose(f);
        return -5;
    }

    int fd = -1;
    int last_err = 0;
    for (int attempt = 0; attempt < VMCH_CONNECT_ATTEMPTS; attempt++) {
        fd = connect_loopback_timeout(VMCH_ELFLDR_PORT, VMCH_CONNECT_TIMEOUT_MS, &last_err);
        if (fd >= 0)
            break;
        usleep(VMCH_CONNECT_INTERVAL_US);
    }
    if (fd < 0) {
        if (out_errno) *out_errno = last_err;
        fclose(f);
        return -6;
    }

    tune_elfldr_socket(fd);

    int rc = 0;
    size_t total_sent = 0;
    if (send_all(fd, g_stream_buf, first_n, &last_err) != 0) {
        rc = -7;
    } else {
        total_sent += first_n;
        while (total_sent < expected_size) {
            size_t n = fread(g_stream_buf, 1, VMCH_STREAM_CHUNK, f);
            if (n == 0) {
                last_err = ferror(f) ? errno : EIO;
                rc = -4;
                break;
            }
            if (send_all(fd, g_stream_buf, n, &last_err) != 0) {
                rc = -7;
                break;
            }
            total_sent += n;
        }
    }

    if (rc == 0) {
        /* Half-close write side so elfldr sees clean EOF, then poll briefly
         * (<=250ms) so fast-closing ELFs sync cleanly without stalling 3s on
         * resident daemons that keep the socket open. */
        shutdown(fd, SHUT_WR);
        uint64_t drain_deadline = mono_ms() + VMCH_DRAIN_TIMEOUT_MS;
        uint8_t drain[64];
        for (;;) {
            uint64_t now = mono_ms();
            if (now >= drain_deadline)
                break;
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int pr = poll(&pfd, 1, (int)(drain_deadline - now));
            if (pr <= 0) {
                if (pr < 0 && errno == EINTR)
                    continue;
                break;
            }
            ssize_t r = recv(fd, drain, sizeof(drain), MSG_DONTWAIT);
            if (r == 0)
                break;
            if (r < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
        }
    }

    close(fd);
    fclose(f);
    if (out_bytes) *out_bytes = total_sent;
    if (out_errno) *out_errno = last_err;
    return rc;
}

static int send_elf_file(const char *filepath, int max_retries,
                         size_t *out_bytes, int *out_errno) {
    int attempts = max_retries < 1 ? 1 : max_retries;
    int rc = -1;
    for (int i = 1; i <= attempts; i++) {
        rc = send_elf_file_once(filepath, out_bytes, out_errno);
        if (rc == 0)
            return 0;
        /* Only retry transient TCP connect/send failures. */
        if (rc != -6 && rc != -7)
            return rc;
        if (i < attempts) {
            run_log("retry %d/%d for %s after rc=%d errno=%d",
                    i + 1, attempts, filepath, rc, out_errno ? *out_errno : 0);
            usleep(VMCH_RETRY_BACKOFF_US);
        }
    }
    return rc;
}

static int is_process_running(const char *substr) {
    const char *needles[1] = { substr };
    return vmch_proc_find_any_substr(needles, 1, NULL, 0);
}

/* Dismiss WebKit browser (SceNKWebProcess) cleanly by navigating Orbis OS to
 * the Home Screen via libSceShellUIUtil.sprx — avoids OS crash dialogs and
 * keeps WebKit open only for the ~3s profile selection + handoff. */
static void dismiss_webkit_to_home(void) {
    if (!is_process_running("SceNKWebProcess")) {
        run_log("webkit not running (skip dismiss)");
        return;
    }

    int user_prio = 256;
    sceUserServiceInitialize(&user_prio);

    int mod = sceKernelLoadStartModule("/system_ex/common_ex/lib/libSceShellUIUtil.sprx",
                                       0, NULL, 0, NULL, NULL);
    if (mod < 0) {
        run_log("webkit dismiss: load libSceShellUIUtil failed 0x%08x", (uint32_t)mod);
        return;
    }

    int (*p_init)(void) =
        (int (*)(void))(uintptr_t)kernel_dynlib_dlsym(-1, (uint32_t)mod, "sceShellUIUtilInitialize");
    int (*p_launch_uri)(const char *, SceShellUIUtilLaunchByUriParam *) =
        (int (*)(const char *, SceShellUIUtilLaunchByUriParam *))(uintptr_t)kernel_dynlib_dlsym(
            -1, (uint32_t)mod, "sceShellUIUtilLaunchByUri");

    if (!p_init || !p_launch_uri) {
        run_log("webkit dismiss: dlsym libSceShellUIUtil failed");
        return;
    }

    p_init();

    SceShellUIUtilLaunchByUriParam param;
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);

    int uid = 0;
    if (sceUserServiceGetForegroundUser(&uid) != 0 || uid <= 0) {
        if (sceUserServiceGetInitialUser(&uid) != 0 || uid <= 0) {
            uid = 0;
        }
    }
    param.user_id = (uint32_t)uid;

    int rc = p_launch_uri("pshomeui:navigateToHome?bootCondition=psButton", &param);
    run_log("webkit dismiss to home uid=0x%08x rc=0x%08x", param.user_id, (uint32_t)rc);
    usleep(150000);
}

static int read_vfx_status_snap(time_t *out_mtime, char *out_buf, size_t out_len) {
    struct stat st;
    if (stat(VMCH_VFX_STATUS_PATH, &st) != 0) {
        if (out_mtime) *out_mtime = 0;
        if (out_buf && out_len > 0) out_buf[0] = '\0';
        return 0;
    }
    if (out_mtime) *out_mtime = st.st_mtime;
    if (out_buf && out_len > 0) {
        out_buf[0] = '\0';
        FILE *f = fopen(VMCH_VFX_STATUS_PATH, "rb");
        if (f) {
            size_t n = fread(out_buf, 1, out_len - 1, f);
            out_buf[n] = '\0';
            fclose(f);
        }
    }
    return 1;
}

static int read_vfx_ok_mtime(time_t *out_mtime) {
    struct stat st;
    if (stat(VMCH_VFX_OK_PATH, &st) != 0) {
        if (out_mtime) *out_mtime = 0;
        return 0;
    }
    if (out_mtime) *out_mtime = st.st_mtime;
    return 1;
}

static void snapshot_vfx_status(void) {
    read_vfx_status_snap(&g_vfx_before_mtime, g_vfx_before_snap, sizeof(g_vfx_before_snap));
    read_vfx_ok_mtime(&g_vfx_ok_before_mtime);
    g_vfx_snap_taken = 1;
}

static int has_vfx_v1_token(const char *buf) {
    const char *p = strstr(buf, "v=1");
    while (p) {
        int left_ok = (p == buf) || isspace((unsigned char)p[-1]);
        int right_ok = (p[3] == '\0') || isspace((unsigned char)p[3]);
        if (left_ok && right_ok)
            return 1;
        p = strstr(p + 3, "v=1");
    }
    return 0;
}

/* Wait until ViceFX confirms module_start finished claiming 0x8f6b000 — either
 * via fresh ps5-fg-status.txt (world/upscaler active) OR fresh ps5-lsfg-ok.txt
 * (module loaded even while game is still on title/menu screen) — before
 * injecting post-launch payloads like ps5debug-NG.elf and LeonidaLoader. */
static int wait_for_vicefx_ready(int timeout_sec) {
    if (timeout_sec < 5) timeout_sec = 5;
    if (timeout_sec > 300) timeout_sec = 300;
    if (!g_vfx_snap_taken) snapshot_vfx_status();

    run_log("wait-vicefx start timeout=%ds before_status_mtime=%lld before_ok_mtime=%lld",
            timeout_sec, (long long)g_vfx_before_mtime, (long long)g_vfx_ok_before_mtime);
    uint64_t deadline = mono_ms() + (uint64_t)timeout_sec * 1000ULL;
    char cur_buf[256];
    cur_buf[0] = '\0';
    while (mono_ms() < deadline) {
        time_t cur_mtime = 0;
        if (read_vfx_status_snap(&cur_mtime, cur_buf, sizeof(cur_buf))) {
            int changed = (cur_mtime != g_vfx_before_mtime) ||
                          (strcmp(cur_buf, g_vfx_before_snap) != 0);
            if (changed && has_vfx_v1_token(cur_buf)) {
                run_log("wait-vicefx ready via status mtime=%lld (settling 2s)",
                        (long long)cur_mtime);
                usleep(2000000);
                return 0;
            }
        }
        time_t ok_mtime = 0;
        if (read_vfx_ok_mtime(&ok_mtime) && ok_mtime != g_vfx_ok_before_mtime) {
            run_log("wait-vicefx ready via ps5-lsfg-ok mtime=%lld (settling 4s)",
                    (long long)ok_mtime);
            usleep(4000000);
            return 0;
        }
        usleep(500000);
    }
    run_log("wait-vicefx timeout after %ds last_status=\"%.96s\"", timeout_sec, cur_buf);
    return -1;
}

static void launch_title_uri(const char *title_id) {
    if (!title_id || !title_id[0])
        return;

    int user_prio = 256;
    sceUserServiceInitialize(&user_prio);

    int uid = 0;
    if (sceUserServiceGetForegroundUser(&uid) != 0 || uid <= 0) {
        if (sceUserServiceGetInitialUser(&uid) != 0 || uid <= 0) {
            uid = -1;
        }
    }

    LncAppParam param;
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.user_id = uid;
    param.app_opt = 0;
    param.crash_report = 0;
    param.check_flag = 0;

    int init_rc = sceLncUtilInitialize();
    uint32_t app_id = sceLncUtilLaunchApp(title_id, NULL, &param);
    sceLncUtilTerminate();

    run_log("launch title=%s uid=%d init_rc=0x%08x app_id=0x%08x",
            title_id, uid, (uint32_t)init_rc, app_id);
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

static int is_leonida_directive(const char *line) {
    if (!line || line[0] != '#')
        return 0;
    const char *p = line + 1;
    while (*p && isspace((unsigned char)*p))
        p++;
    return strncmp(p, "@leonida", 8) == 0 &&
           (p[8] == '\0' || isspace((unsigned char)p[8]));
}

/* Pre-flight ELF validation before injecting ftpsrv/kstuff:
 * aborts immediately if any critical ELF (ftpsrv, kstuff*, OnionHEN) is missing
 * or corrupt; warns on missing optional ELFs so the chain can skip them cleanly. */
static int preflight_check_profile(const char *profile_path, const char *configured_leonida,
                                   char *bad_crit_out, size_t bad_crit_len,
                                   int *out_missing_opt) {
    if (bad_crit_out && bad_crit_len > 0) bad_crit_out[0] = '\0';
    if (out_missing_opt) *out_missing_opt = 0;

    FILE *pf = fopen(profile_path, "r");
    if (!pf)
        return -1;

    char line[256];
    char elf_path[320];
    while (fgets(line, sizeof(line), pf) != NULL) {
        trim_line(line);
        if (!line[0] || line[0] == '!')
            continue;
        if (is_leonida_directive(line)) {
            char resolved[128];
            if (!resolve_leonida_elf(configured_leonida, resolved, sizeof(resolved))) {
                run_log_fast("preflight warn missing=@leonida");
                if (out_missing_opt) (*out_missing_opt)++;
            }
            continue;
        }
        if (line[0] == '#')
            continue;
        if (!is_safe_filename(line))
            continue;

        snprintf(elf_path, sizeof(elf_path), "%s/payloads/%s", VMCH_DATA_DIR, line);
        int rc = validate_elf_header_file(elf_path);
        if (rc != 0) {
            if (is_critical_elf(line)) {
                run_log("preflight abort critical=%s rc=%d", line, rc);
                if (bad_crit_out && bad_crit_len > 0) {
                    snprintf(bad_crit_out, bad_crit_len, "%s", line);
                }
                fclose(pf);
                return -2;
            }
            run_log_fast("preflight warn optional=%s rc=%d", line, rc);
            if (out_missing_opt) (*out_missing_opt)++;
        }
    }

    fclose(pf);
    run_log("preflight ok missing_opt=%d", out_missing_opt ? *out_missing_opt : 0);
    return 0;
}

int main(void) {
    run_log_open();

    char default_profile[128];
    char launch_title[64];
    char leonida_elf[128];
    int launch_delay_sec = 2;
    load_config(default_profile, sizeof(default_profile),
                launch_title, sizeof(launch_title),
                leonida_elf, sizeof(leonida_elf),
                &launch_delay_sec);

    char slot_val[96];
    read_slot_value(slot_val, sizeof(slot_val));
    run_log("start version=%s slot=%s default=%s title=%s leonida=%s delay=%ds",
            VMCH_VERSION, slot_val, default_profile, launch_title, leonida_elf, launch_delay_sec);

    /* Fast path: on-demand warm-boot actions skip warm-session probe. */
    if (strcmp(slot_val, "ACTION:LEONIDA") == 0) {
        char resolved[128];
        if (!resolve_leonida_elf(leonida_elf, resolved, sizeof(resolved))) {
            run_log("action=LEONIDA missing in %s/payloads/", VMCH_DATA_DIR);
            vmch_notify("Vice Machine: LeonidaLoader*.elf no encontrado en %s/payloads/", VMCH_DATA_DIR);
            run_log_close();
            return 1;
        }
        /* Guard against 0x8f6b000 collision right after ACTION:RESTART_GAME:
         * ViceFX is considered ready if ps5-fg-status.txt is fresh (<=30s) OR
         * ps5-lsfg-ok.txt was written after ps5-fg-auto.pid (module loaded on title screen). */
        struct stat vfx_pid_st;
        if (sceSystemServiceGetAppIdOfRunningBigApp() > 0 &&
            stat("/data/viceFx/ps5-fg-auto.pid", &vfx_pid_st) == 0) {
            time_t vfx_mtime = 0;
            time_t ok_mtime = 0;
            char st_buf[256];
            int have_st = read_vfx_status_snap(&vfx_mtime, st_buf, sizeof(st_buf));
            int have_ok = read_vfx_ok_mtime(&ok_mtime);
            time_t now_s = time(NULL);
            int status_live = have_st && has_vfx_v1_token(st_buf) &&
                              (now_s <= 0 || (now_s - vfx_mtime) <= 30);
            int module_loaded = have_ok && (ok_mtime >= vfx_pid_st.st_mtime);
            if (!status_live && !module_loaded) {
                snapshot_vfx_status();
                run_log("action=LEONIDA waiting for ViceFX settle (have_st=%d have_ok=%d age=%llds)",
                        have_st, have_ok, (long long)(now_s - vfx_mtime));
                vmch_notify("Vice Machine: esperando ViceFX antes de Leonida...");
                if (wait_for_vicefx_ready(30) != 0) {
                    run_log("action=LEONIDA abort: ViceFX not ready after 30s");
                    vmch_notify("Vice Machine: ViceFX no listo; Leonida cancelado por seguridad");
                    run_log_close();
                    return 1;
                }
            }
        }
        /* Ensure ps5debug-NG (:744) is running so Leonida code toggles work even
         * if a prior post-launch step was skipped. */
        if (!tcp_port_open(VMCH_PS5DEBUG_PORT)) {
            char dbg_path[320];
            snprintf(dbg_path, sizeof(dbg_path), "%s/payloads/ps5debug-NG.elf", VMCH_DATA_DIR);
            if (validate_elf_header_file(dbg_path) == 0) {
                size_t dbg_sent = 0;
                int dbg_err = 0;
                int dbg_rc = send_elf_file(dbg_path, 2, &dbg_sent, &dbg_err);
                run_log("action=LEONIDA auto-ps5debug rc=%d bytes=%zu errno=%d",
                        dbg_rc, dbg_sent, dbg_err);
                if (dbg_rc == 0)
                    usleep(1000000);
            }
        }
        char path[320];
        size_t sent = 0;
        int err = 0;
        snprintf(path, sizeof(path), "%s/payloads/%s", VMCH_DATA_DIR, resolved);
        int rc = send_elf_file(path, 2, &sent, &err);
        run_log("action=LEONIDA elf=%s rc=%d bytes=%zu errno=%d", resolved, rc, sent, err);
        if (rc == 0) {
            vmch_notify("Vice Machine: %s lanzado", resolved);
            dismiss_webkit_to_home();
            run_log_close();
            return 0;
        }
        vmch_notify("Vice Machine: error lanzando %s (rc=%d)", resolved, rc);
        run_log_close();
        return 1;
    }

    if (strcmp(slot_val, "ACTION:LAUNCH_GAME") == 0) {
        dismiss_webkit_to_home();
        launch_title_uri(launch_title);
        run_log_close();
        return 0;
    }

    if (strcmp(slot_val, "ACTION:RESTART_GAME") == 0) {
        /* Query running BigApp BEFORE dismissing WebKit so suspended GTA VI
         * is reliably detected; fall back to sceLncUtilGetAppIdOfRunningBigApp. */
        int running_id = sceSystemServiceGetAppIdOfRunningBigApp();
        if (running_id <= 0) {
            sceLncUtilInitialize();
            int lnc_id = sceLncUtilGetAppIdOfRunningBigApp();
            sceLncUtilTerminate();
            if (lnc_id > 0)
                running_id = lnc_id;
        }
        run_log("action=RESTART_GAME title=%s running_app_id=0x%08x",
                launch_title, (uint32_t)running_id);
        dismiss_webkit_to_home();
        if (running_id > 0) {
            int krc = sceSystemServiceKillApp(running_id, -1, 0, 0);
            run_log("restart_game kill app_id=0x%08x rc=0x%08x",
                    (uint32_t)running_id, (uint32_t)krc);
            vmch_notify("Vice Machine: reiniciando %s...", launch_title);
            uint64_t deadline = mono_ms() + 6000ULL;
            while (mono_ms() < deadline) {
                if (sceSystemServiceGetAppIdOfRunningBigApp() <= 0)
                    break;
                usleep(250000);
            }
            usleep(1000000);
        }
        launch_title_uri(launch_title);
        run_log_close();
        return 0;
    }

    /* Native RAM-only Anti-Double-kstuff Guard */
    char warm_reason[48] = {0};
    int warm = is_warm_session(warm_reason, sizeof(warm_reason));
    run_log("session=%s", warm_reason);
    if (warm) {
        vmch_notify("Vice Machine: sesion activa (%s) — kstuff/OnionHEN bloqueados", warm_reason);
        run_log_close();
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
        run_log("error profile not found: %s errno=%d", profile_path, errno);
        vmch_notify("Vice Machine: perfil no encontrado\n%s", profile_path);
        run_log_close();
        return 1;
    }
    fclose(pf);

    /* Pre-flight validation before running any ELF in the chain */
    char bad_crit[128] = {0};
    int missing_opt = 0;
    if (preflight_check_profile(profile_path, leonida_elf,
                                bad_crit, sizeof(bad_crit), &missing_opt) != 0) {
        vmch_notify("Vice Machine: falta/corrupto %s\nRevisa %s/payloads/", bad_crit, VMCH_DATA_DIR);
        dismiss_webkit_to_home();
        run_log_close();
        return 1;
    }

    pf = fopen(profile_path, "r");
    if (!pf) {
        run_log("error reopen profile failed: %s errno=%d", profile_path, errno);
        run_log_close();
        return 1;
    }

    run_log("profile=%s", profile_name);
    if (missing_opt > 0) {
        vmch_notify("Vice Machine: ejecutando %s (%d opcional(es) omitido(s))",
                    profile_name, missing_opt);
    } else {
        vmch_notify("Vice Machine: ejecutando %s", profile_name);
    }
    /* WebKit handoff is complete; close browser immediately so it stays open
     * only for the profile selector while payloads run natively in background. */
    dismiss_webkit_to_home();

    char line[256];
    int ok_count = 0;
    int fail_count = 0;
    int skip_count = 0;
    int no_auto_launch = 0;
    int launched_early = 0;
    int post_aborted = 0;
    int kstuff_sent = 0;
    int aborted = 0;
    while (fgets(line, sizeof(line), pf) != NULL) {
        trim_line(line);
        if (!line[0])
            continue;

        char resolved_elf[128];
        const char *target_elf = line;
        if (is_leonida_directive(line)) {
            if (!resolve_leonida_elf(leonida_elf, resolved_elf, sizeof(resolved_elf))) {
                run_log_fast("skip optional missing @leonida");
                skip_count++;
                continue;
            }
            target_elf = resolved_elf;
        } else if (line[0] == '#') {
            handle_profile_directive(line, &no_auto_launch, &launched_early,
                                     &post_aborted, launch_title, sizeof(launch_title));
            if (post_aborted)
                break;
            continue;
        } else if (line[0] == '!') {
            int ms = atoi(line + 1);
            if (ms > 0 && ms <= 60000) {
                run_log_fast("delay %dms", ms);
                usleep((useconds_t)ms * 1000u);
            }
            continue;
        } else if (!is_safe_filename(line)) {
            continue;
        }

        /* Prevent duplicate kstuff*.elf inside a single profile without blocking
         * subsequent daemons (OnionHEN.elf, ps5debug-NG.elf, pldmgr.elf). */
        int is_kstuff = is_kstuff_name(target_elf);
        if (kstuff_sent && is_kstuff) {
            run_log("skip duplicate %s", target_elf);
            continue;
        }

        char elf_path[320];
        snprintf(elf_path, sizeof(elf_path), "%s/payloads/%s", VMCH_DATA_DIR, target_elf);

        int is_crit = is_critical_elf(target_elf);
        if (!is_crit && validate_elf_header_file(elf_path) != 0) {
            run_log_fast("skip optional invalid/missing %s", target_elf);
            skip_count++;
            continue;
        }

        int is_onion = str_ieq(target_elf, "OnionHEN.elf");
        int retries = is_onion ? 3 : 2;

        if (is_crit) {
            run_log("send start %s (retries=%d)", target_elf, retries);
        } else {
            run_log_fast("send start %s (retries=%d)", target_elf, retries);
        }
        uint64_t t0 = mono_ms();
        size_t sent_bytes = 0;
        int send_errno = 0;
        int rc = send_elf_file(elf_path, retries, &sent_bytes, &send_errno);
        uint64_t dt = mono_ms() - t0;
        if (is_crit || rc != 0) {
            run_log("send done %s rc=%d bytes=%zu dt=%llums errno=%d",
                    target_elf, rc, sent_bytes, (unsigned long long)dt, send_errno);
        } else {
            run_log_fast("send done %s rc=%d bytes=%zu dt=%llums errno=%d",
                         target_elf, rc, sent_bytes, (unsigned long long)dt, send_errno);
        }

        if (rc == 0) {
            ok_count++;
            if (is_kstuff) {
                kstuff_sent = 1;
            }
        } else {
            fail_count++;
            if (is_kstuff) {
                run_log("abort chain: %s failed (rc=%d)", target_elf, rc);
                vmch_notify("Vice Machine: fallo %s (rc=%d) — cadena detenida", target_elf, rc);
                aborted = 1;
                break;
            }
            if (is_onion) {
                vmch_notify("Vice Machine: fallo OnionHEN.elf (rc=%d, err=%d)", rc, send_errno);
            }
        }
    }
    fclose(pf);

    run_log("summary ok=%d fail=%d skip=%d aborted=%d post_aborted=%d no_auto_launch=%d",
            ok_count, fail_count, skip_count, aborted, post_aborted, no_auto_launch);

    if (!aborted) {
        if (fail_count == 0 && !post_aborted) {
            if (launched_early) {
                vmch_notify("Vice Machine listo (%d payloads)\nViceFX + servicios activos", ok_count);
            } else if (!no_auto_launch && launch_title[0]) {
                vmch_notify("Vice Machine listo (%d payloads)\nAbriendo %s...", ok_count, launch_title);
            } else {
                vmch_notify("Vice Machine listo (%d payloads)\nOrbis OS operativo", ok_count);
            }
        } else if (fail_count > 0) {
            vmch_notify("Vice Machine: %d OK, %d omitidos/error (ver last_run.log)", ok_count, fail_count);
        }

        if (!launched_early && !no_auto_launch && launch_title[0]) {
            if (launch_delay_sec > 0)
                sleep((unsigned int)launch_delay_sec);
            launch_title_uri(launch_title);
        }
    }

    run_log_close();
    return (fail_count == 0 && !aborted && !post_aborted) ? 0 : 1;
}
