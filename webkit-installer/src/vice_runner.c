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
#include <ps5/mdbg.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "vicemachine.h"
#include "vmch_proc.h"
#include "vmch_xml_patch.h"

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
#define VMCH_DRAIN_TIMEOUT_MS 40
#define VMCH_RETRY_BACKOFF_US 1500000
#define VMCH_LOG_PATH VMCH_DATA_DIR "/last_run.log"
#define VMCH_ACTION_LOG_PATH VMCH_DATA_DIR "/last_action.log"
#define VMCH_SHUTDOWN_LOG_PATH VMCH_DATA_DIR "/last_shutdown.log"
#define VMCH_SYS_STATE_FLAG_NAME "SceSystemStateMgrInfo"
#define VMCH_SYS_STATUS_FLAG_NAME "SceSystemStateMgrStatus"
#define VMCH_SYS_STATE_SHUTDOWN_ON_GOING 100ULL
#define VMCH_SYS_STATUS_TURN_OFF_REQUEST 0x100ULL
#define VMCH_SYS_STATUS_REBOOT_REQUEST 0x200ULL
#define VMCH_EVFLAG_WAITMODE_OR 2U
#define VMCH_EVFLAG_ALL_BITS UINT64_MAX
#define VMCH_VFX_STATUS_PATH "/data/viceFx/ps5-fg-status.txt"
#define VMCH_VFX_OK_PATH "/data/viceFx/ps5-framegen-logs/ps5-lsfg-ok.txt"
#define VMCH_QSSR_LOG_PATH "/data/VI-QSSR/payload.log"
#define VMCH_QSSR_ALT_LOG_PATH "/data/QSSR/payload.log"
#define VMCH_PLDMGR_PAYLOADS_DIR "/data/pldmgr/payloads"
#define VMCH_PS5DEBUG_PORT 744
#define VMCH_KLOG_PORT 3232
#define VMCH_LEONIDA_EE_UDP_PORT 47991
#define VMCH_VI_QSSR_UDP_PORT 47992
#define VMCH_FAN_DEVICE "/dev/icc_fan"
#define VMCH_FAN_OPEN_FLAGS 0x10002
#define VMCH_FAN_GET_AUTOSERVO 0xC01C8F08UL
#define VMCH_FAN_SET_AUTOSERVO 0xC01C8F07UL
#define VMCH_FAN_CONFIG_SIZE 28
#define VMCH_FAN_DAEMON_NAME "vmch_fan"
#define VMCH_FAN_MIN_C 55
#define VMCH_FAN_MAX_C 85
#define VMCH_FAN_DEFAULT_C 70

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
static off_t g_qssr_log_before_size = 0;
static int g_qssr_snap_taken = 0;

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

typedef intptr_t vmch_evflag_t;

extern int sceKernelGetAppInfo(pid_t pid, void *info);
extern int sceKernelOpenEventFlag(vmch_evflag_t *ef, const char *name);
extern int sceKernelPollEventFlag(vmch_evflag_t ef, uint64_t bit_pattern,
                                  unsigned int wait_mode, uint64_t *result_pattern);
extern int sceKernelCloseEventFlag(vmch_evflag_t ef);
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

static void run_log_open_path(const char *path) {
    g_start_ms = mono_ms();
    g_log_fp = fopen(path, "wb");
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

static int g_quiet_notify = 0;
static int g_dev_mode = 0;
static int g_qssr_gfx_trim = 0;

static void vmch_notify_raw(const char *fmt, va_list args) {
    notify_request_t req;
    memset(&req, 0, sizeof(req));
    vsnprintf(req.message, sizeof(req.message), fmt, args);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static void vmch_notify(const char *fmt, ...) {
    if (g_quiet_notify)
        return;
    va_list args;
    va_start(args, fmt);
    vmch_notify_raw(fmt, args);
    va_end(args);
}

static void vmch_notify_err(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vmch_notify_raw(fmt, args);
    va_end(args);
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

static int is_hen_elf(const char *name);

static int is_critical_elf(const char *name) {
    return str_ieq(name, "ftpsrv.elf") || is_kstuff_name(name) || is_hen_elf(name);
}

static int is_hen_elf(const char *name) {
    if (!name)
        return 0;
    size_t len = strlen(name);
    if (len < 12 || !str_ieq(name + len - 4, ".elf"))
        return 0;
    if (str_ieq(name, "OnionHEN.elf"))
        return 1;
    const char *prefix = "onionhen";
    for (size_t i = 0; i < 8; i++) {
        if (tolower((unsigned char)name[i]) != prefix[i])
            return 0;
    }
    char next = name[8];
    return next == '.' || next == '-' || next == '_';
}

/* Decode PS5 BCD firmware version from kernel_get_fw_version() (e.g. 0x13600007 -> 1360). */
static int get_fw_decimal(void) {
    uint32_t raw = kernel_get_fw_version();
    uint32_t bcd = (raw >> 16) & 0xffffu;
    int major = (int)(((bcd >> 12) & 0xfu) * 10u + ((bcd >> 8) & 0xfu));
    int minor = (int)(((bcd >> 4) & 0xfu) * 10u + (bcd & 0xfu));
    return major * 100 + minor;
}

/* Parse '# @if-fw <=13.60 payload.elf' or '# @if-fw >=14.00 payload.elf'.
 * Returns 1 if line is an @if-fw directive; sets *out_match=1 and fills out_elf when active. */
static int parse_if_fw_directive(const char *line, int fw_dec, int *out_match,
                                 char *out_elf, size_t out_len) {
    if (out_match) *out_match = 0;
    if (out_elf && out_len > 0) out_elf[0] = '\0';
    if (!line || line[0] != '#')
        return 0;
    const char *p = line + 1;
    while (*p && isspace((unsigned char)*p)) p++;
    if (strncmp(p, "@if-fw", 6) != 0 || !isspace((unsigned char)p[6]))
        return 0;
    p += 6;
    while (*p && isspace((unsigned char)*p)) p++;

    int op = 0; /* 1: <=, 2: >=, 3: <, 4: >, 5: == */
    if (p[0] == '<' && p[1] == '=') { op = 1; p += 2; }
    else if (p[0] == '>' && p[1] == '=') { op = 2; p += 2; }
    else if (p[0] == '<') { op = 3; p += 1; }
    else if (p[0] == '>') { op = 4; p += 1; }
    else if (p[0] == '=' && p[1] == '=') { op = 5; p += 2; }
    else return 1;

    while (*p && isspace((unsigned char)*p)) p++;
    int maj = 0, min = 0;
    if (!isdigit((unsigned char)*p))
        return 1;
    while (isdigit((unsigned char)*p)) { maj = maj * 10 + (*p - '0'); p++; }
    if (*p == '.') {
        p++;
        int digits = 0;
        while (isdigit((unsigned char)*p) && digits < 2) {
            min = min * 10 + (*p - '0');
            p++;
            digits++;
        }
        if (digits == 1) min *= 10;
        while (isdigit((unsigned char)*p)) p++;
    }
    int target_fw = maj * 100 + min;

    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p)
        return 1;

    int cond = 0;
    if (fw_dec > 0) {
        if (op == 1) cond = (fw_dec <= target_fw);
        else if (op == 2) cond = (fw_dec >= target_fw);
        else if (op == 3) cond = (fw_dec < target_fw);
        else if (op == 4) cond = (fw_dec > target_fw);
        else if (op == 5) cond = (fw_dec == target_fw);
    }
    if (out_match) *out_match = cond;
    if (cond && out_elf && out_len > 0) {
        size_t i = 0;
        while (*p && !isspace((unsigned char)*p) && i + 1 < out_len)
            out_elf[i++] = *p++;
        out_elf[i] = '\0';
    }
    return 1;
}

/* Native PS5 hardware fan target via /dev/icc_fan (keeps console <= 70 C even
 * without OnionHEN). Reads 28-byte autoservo config, updates byte [5], writes,
 * and verifies readback. */
static int apply_fan_target_once(int target_c, int *out_prev_c, int *out_verified_c) {
    if (out_prev_c) *out_prev_c = -1;
    if (out_verified_c) *out_verified_c = -1;
    if (target_c < VMCH_FAN_MIN_C || target_c > VMCH_FAN_MAX_C)
        return 0;

    int fd = open(VMCH_FAN_DEVICE, VMCH_FAN_OPEN_FLAGS);
    if (fd < 0)
        return -1;

    uint8_t cfg[VMCH_FAN_CONFIG_SIZE];
    memset(cfg, 0, sizeof(cfg));
    if (ioctl(fd, VMCH_FAN_GET_AUTOSERVO, cfg) != 0) {
        close(fd);
        return -2;
    }
    if (out_prev_c) *out_prev_c = (int)cfg[5];

    if ((int)cfg[5] == target_c) {
        if (out_verified_c) *out_verified_c = target_c;
        close(fd);
        return 0;
    }

    cfg[5] = (uint8_t)target_c;
    if (ioctl(fd, VMCH_FAN_SET_AUTOSERVO, cfg) != 0) {
        close(fd);
        return -3;
    }

    uint8_t check[VMCH_FAN_CONFIG_SIZE];
    memset(check, 0, sizeof(check));
    int ok = (ioctl(fd, VMCH_FAN_GET_AUTOSERVO, check) == 0 && (int)check[5] == target_c);
    if (out_verified_c) *out_verified_c = (int)check[5];
    close(fd);
    return ok ? 0 : -4;
}

static volatile sig_atomic_t g_fan_stop = 0;

static void on_fan_term(int sig) {
    (void)sig;
    g_fan_stop = 1;
}

/* Only SHUTDOWN_ON_GOING (100 in low 32 bits of SceSystemStateMgrInfo, e.g.
 * 0x100000064 on FW 13.60) and explicit TURN_OFF (0x100) / REBOOT (0x200)
 * identify full power-off or reboot. Excludes Rest Mode (0x400 / 300 / 500) and
 * ShellUI's generic 0x200000 bit (also set on Rest Mode entry). */
static int is_full_shutdown_requested(uint64_t state, uint64_t status) {
    uint32_t low_state = (uint32_t)(state & 0xffffffffULL);
    return low_state == (uint32_t)VMCH_SYS_STATE_SHUTDOWN_ON_GOING ||
           (status & (VMCH_SYS_STATUS_TURN_OFF_REQUEST |
                      VMCH_SYS_STATUS_REBOOT_REQUEST)) != 0ULL;
}

static pid_t read_pid_file_simple(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    char buf[64] = {0};
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    long val = 0;
    if (sscanf(buf, "%ld", &val) == 1 && val > 1)
        return (pid_t)val;
    return -1;
}

static void add_unique_pid(pid_t *arr, size_t *count, size_t cap, pid_t pid) {
    if (!arr || !count || pid <= 1 || pid == getpid())
        return;
    for (size_t i = 0; i < *count; i++) {
        if (arr[i] == pid)
            return;
    }
    if (*count < cap)
        arr[(*count)++] = pid;
}

static int stop_pid_group(const pid_t *pids, size_t count, int wait_ms,
                          int *out_term, int *out_kill) {
    int termed = 0, killed = 0;
    for (size_t i = 0; i < count; i++) {
        if (kill(pids[i], SIGTERM) == 0)
            termed++;
    }
    if (termed > 0 && wait_ms > 0) {
        uint64_t deadline = mono_ms() + (uint64_t)wait_ms;
        while (mono_ms() < deadline) {
            int alive = 0;
            for (size_t i = 0; i < count; i++) {
                if (kill(pids[i], 0) == 0) {
                    alive = 1;
                    break;
                }
            }
            if (!alive)
                break;
            usleep(50000);
        }
    }
    for (size_t i = 0; i < count; i++) {
        if (kill(pids[i], 0) == 0) {
            if (kill(pids[i], SIGKILL) == 0)
                killed++;
        }
    }
    if (out_term) *out_term += termed;
    if (out_kill) *out_kill += killed;
    return termed + killed;
}

/* Event-driven graceful shutdown teardown: releases GPU BAR 0xe0600000 (vrr-on)
 * FIRST via SIGTERM so baseline VRR is restored before Orbis powers down DCN 2.0,
 * then stops non-kstuff homebrew daemons (SIGTERM -> 400ms -> SIGKILL fallback),
 * writes an fsynced audit log, and flushes SSD buffers via sync(). Never touches
 * kstuff or Orbis OS processes. */
static void quiesce_daemons_for_shutdown(uint64_t state, uint64_t status) {
    uint64_t t0 = mono_ms();
    static const char *const k_excludes[] = { "kstuff", "sceshell", "scesyscore", "vmch_fan" };

    /* Phase 1: stop vrr-on / vrr-lfcd first (releases GPU BAR 0xe0600000 DMAP;
     * note vrr-on runs with ki_tdname="payload.elf" on FW 13.60 and writes its
     * PID to /data/ps5-vrr-unlock/watch.pid and lfc-active). Allow up to
     * 1500 ms for SIGTERM baseline restore before SIGKILL fallback. */
    static const char *const k_vrr_names[] = { "vrr-on", "vrr-lfc", "lfcd", "payload.elf" };
    pid_t vrr_pids[8];
    size_t vrr_n = vmch_proc_collect_matching(k_vrr_names, sizeof(k_vrr_names) / sizeof(k_vrr_names[0]),
                                              k_excludes, sizeof(k_excludes) / sizeof(k_excludes[0]),
                                              vrr_pids, sizeof(vrr_pids) / sizeof(vrr_pids[0]));
    add_unique_pid(vrr_pids, &vrr_n, sizeof(vrr_pids) / sizeof(vrr_pids[0]),
                   read_pid_file_simple("/data/ps5-vrr-unlock/watch.pid"));
    add_unique_pid(vrr_pids, &vrr_n, sizeof(vrr_pids) / sizeof(vrr_pids[0]),
                   read_pid_file_simple("/data/ps5-vrr-unlock/lfc-active"));
    int vrr_term = 0, vrr_kill = 0;
    stop_pid_group(vrr_pids, vrr_n, 1500, &vrr_term, &vrr_kill);

    /* Phase 2: stop all non-kstuff homebrew daemons including elfldr.elf
     * (leave kstuff.elf alone so its own ShellCore/FPKG shutdown runs cleanly;
     * leave klogsrv alive when dev_mode=1 for live shutdown klog capture). */
    static const char *const k_daemon_names_prod[] = {
        "vi.qssr", "qssr", "leonida", "vicefx", "mvfg", "vicetuner",
        "wheelpad", "pldmgr", "ftpsrv", "klogsrv", "klogcap", "ps5debug", "elfldr"
    };
    static const char *const k_daemon_names_dev[] = {
        "vi.qssr", "qssr", "leonida", "vicefx", "mvfg", "vicetuner",
        "wheelpad", "pldmgr", "ftpsrv", "ps5debug", "elfldr"
    };
    const char *const *d_names = g_dev_mode ? k_daemon_names_dev : k_daemon_names_prod;
    size_t d_name_cnt = g_dev_mode ? (sizeof(k_daemon_names_dev) / sizeof(k_daemon_names_dev[0]))
                                   : (sizeof(k_daemon_names_prod) / sizeof(k_daemon_names_prod[0]));
    pid_t d_pids[32];
    size_t d_n = vmch_proc_collect_matching(d_names, d_name_cnt,
                                            k_excludes, sizeof(k_excludes) / sizeof(k_excludes[0]),
                                            d_pids, sizeof(d_pids) / sizeof(d_pids[0]));
    add_unique_pid(d_pids, &d_n, sizeof(d_pids) / sizeof(d_pids[0]),
                   read_pid_file_simple("/data/viceFx/ps5-fg-auto.pid"));
    int d_term = 0, d_kill = 0;
    stop_pid_group(d_pids, d_n, 400, &d_term, &d_kill);

    FILE *sf = fopen(VMCH_SHUTDOWN_LOG_PATH, "wb");
    if (sf) {
        fprintf(sf,
                "shutdown_supervisor version=%s state=%llu status=0x%llx vrr=%d/%d daemons=%d/%d dt=%llums\n",
                VMCH_VERSION, (unsigned long long)state, (unsigned long long)status,
                vrr_term, vrr_kill, d_term, d_kill, (unsigned long long)(mono_ms() - t0));
        fflush(sf);
        fsync(fileno(sf));
        fclose(sf);
    }
    sync();
}

/* Lightweight self-deduplicating supervisor daemon (single fork() — double-fork
 * + waitpid triggers a PS5 kstuff KP on FW 13.60):
 * - Polls Orbis OS SceSystemStateMgrInfo/SceSystemStateMgrStatus every 200 ms to
 *   quiesce vrr-on (GPU BAR) + homebrew daemons & sync() BEFORE power-off/reboot.
 * - When manage_fan != 0, also holds /dev/icc_fan at target_c every 15 s. */
static void start_fan_watchdog(int target_c, int manage_fan) {
    if (manage_fan && (target_c < VMCH_FAN_MIN_C || target_c > VMCH_FAN_MAX_C))
        manage_fan = 0;

    for (int i = 0; i < 4; i++) {
        pid_t old = vmch_proc_find_exact(VMCH_FAN_DAEMON_NAME);
        if (old <= 0 || old == getpid())
            break;
        kill(old, SIGTERM);
        usleep(100000);
        if (vmch_proc_find_exact(VMCH_FAN_DAEMON_NAME) == old) {
            kill(old, SIGKILL);
            usleep(100000);
        }
    }

    if (g_log_fp)
        fflush(g_log_fp);

    pid_t pid = fork();
    if (pid != 0)
        return;

    if (g_log_fp) {
        fclose(g_log_fp);
        g_log_fp = NULL;
    }

    setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        dup2(devnull, 0);
        dup2(devnull, 1);
        dup2(devnull, 2);
        if (devnull > 2)
            close(devnull);
    }
    int max_fd = (int)sysconf(_SC_OPEN_MAX);
    if (max_fd < 256 || max_fd > 4096)
        max_fd = 1024;
    for (int fd = 3; fd < max_fd; fd++) {
        close(fd);
    }
#ifdef SYS_thr_set_name
    syscall(SYS_thr_set_name, -1, VMCH_FAN_DAEMON_NAME);
#endif
    g_fan_stop = 0;
    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_fan_term;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    vmch_evflag_t ef_state = -1;
    vmch_evflag_t ef_status = -1;
    if (sceKernelOpenEventFlag(&ef_state, VMCH_SYS_STATE_FLAG_NAME) < 0)
        ef_state = -1;
    if (sceKernelOpenEventFlag(&ef_status, VMCH_SYS_STATUS_FLAG_NAME) < 0)
        ef_status = -1;

    int consec_fan_fail = 0;
    uint64_t next_fan_ms = 0;
    while (!g_fan_stop) {
        uint64_t state_val = 0, status_val = 0;
        if (ef_state >= 0) {
            (void)sceKernelPollEventFlag(ef_state, VMCH_EVFLAG_ALL_BITS,
                                         VMCH_EVFLAG_WAITMODE_OR, &state_val);
        }
        if (ef_status >= 0) {
            (void)sceKernelPollEventFlag(ef_status, VMCH_EVFLAG_ALL_BITS,
                                         VMCH_EVFLAG_WAITMODE_OR, &status_val);
        }
        if (is_full_shutdown_requested(state_val, status_val)) {
            quiesce_daemons_for_shutdown(state_val, status_val);
            break;
        }

        uint64_t now = mono_ms();
        if (manage_fan && now >= next_fan_ms) {
            if (apply_fan_target_once(target_c, NULL, NULL) == 0) {
                consec_fan_fail = 0;
            } else if (++consec_fan_fail >= 3) {
                manage_fan = 0;
            }
            next_fan_ms = now + 15000ULL;
        }
        usleep(200000);
    }

    if (ef_state >= 0)
        (void)sceKernelCloseEventFlag(ef_state);
    if (ef_status >= 0)
        (void)sceKernelCloseEventFlag(ef_status);
    _exit(0);
}

static int str_istarts_with(const char *s, const char *prefix);

static int is_vicefx_name(const char *name) {
    return str_istarts_with(name, "ps5-vicefx") ||
           str_istarts_with(name, "ps5-mvfg");
}

/* Sync ViceFX's native /data/viceFx/ps5-fg-fan-<C> flag so auto-ps5-mvfg.elf
 * holds the target temperature natively without spawning an extra fork() daemon. */
static void sync_vicefx_fan_flag(int target_c) {
    static const char *const all_flags[] = {
        "/data/viceFx/ps5-fg-fan-50",
        "/data/viceFx/ps5-fg-fan-55",
        "/data/viceFx/ps5-fg-fan-60",
        "/data/viceFx/ps5-fg-fan-65",
        "/data/viceFx/ps5-fg-fan-70",
    };
    if (target_c < VMCH_FAN_MIN_C || target_c > 72) {
        run_log_fast("fan_target vicefx skip native flag for target=%dC (supported <=72C)", target_c);
        return;
    }
    const char *flag = "/data/viceFx/ps5-fg-fan-70";
    if (target_c <= 52) flag = "/data/viceFx/ps5-fg-fan-50";
    else if (target_c <= 57) flag = "/data/viceFx/ps5-fg-fan-55";
    else if (target_c <= 62) flag = "/data/viceFx/ps5-fg-fan-60";
    else if (target_c <= 67) flag = "/data/viceFx/ps5-fg-fan-65";
    for (size_t i = 0; i < sizeof(all_flags) / sizeof(all_flags[0]); i++) {
        if (strcmp(all_flags[i], flag) != 0)
            rmdir(all_flags[i]);
    }
    int rc = mkdir(flag, 0777);
    int err = (rc == 0 || errno == EEXIST) ? 0 : errno;
    run_log_fast("fan_target vicefx native flag=%s err=%d", flag, err);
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
static int extract_json_string(const char *json, const char *key, char *out, size_t out_len);

static int str_istarts_with(const char *s, const char *prefix) {
    if (!s || !prefix)
        return 0;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix))
            return 0;
        s++;
        prefix++;
    }
    return 1;
}

static int str_iends_with(const char *s, const char *suffix) {
    if (!s || !suffix)
        return 0;
    size_t slen = strlen(s);
    size_t flen = strlen(suffix);
    if (slen < flen)
        return 0;
    return str_ieq(s + slen - flen, suffix);
}

static int is_backup_elf_name(const char *name) {
    return str_iends_with(name, ".orig.elf") || str_iends_with(name, ".bak.elf");
}

static int has_stem_boundary(char c) {
    return c == '\0' || c == '.' || c == '-' || c == '_';
}

static int match_stem_prefix(const char *cand, const char *stem) {
    size_t slen = strlen(stem);
    return str_istarts_with(cand, stem) && has_stem_boundary(cand[slen]);
}

/* Match a profile payload name (e.g. ftpsrv.elf, kstuff.elf, OnionHEN.elf,
 * ps5debug-NG.elf, ps5-vicefx.elf, vrr-on.elf, pldmgr.elf, LeonidaLoader*.elf)
 * against versioned filenames inside /data/pldmgr/payloads/. */
static int payload_stem_matches(const char *wanted, const char *cand) {
    if (!wanted || !cand || !is_safe_filename(cand))
        return 0;
    if (!str_iends_with(cand, ".elf") || is_backup_elf_name(cand))
        return 0;
    if (str_ieq(wanted, cand))
        return 1;

    if (str_istarts_with(wanted, "ftpsrv"))
        return match_stem_prefix(cand, "ftpsrv");
    if (is_kstuff_name(wanted))
        return match_stem_prefix(cand, "kstuff");
    if (str_istarts_with(wanted, "onionhen"))
        return match_stem_prefix(cand, "onionhen");
    if (str_istarts_with(wanted, "ps5debug"))
        return match_stem_prefix(cand, "ps5debug");
    if (str_istarts_with(wanted, "vrr-on"))
        return match_stem_prefix(cand, "vrr-on");
    if (str_istarts_with(wanted, "ps5-vicefx") || str_istarts_with(wanted, "vicefx"))
        return match_stem_prefix(cand, "ps5-vicefx") || match_stem_prefix(cand, "vicefx");
    if (str_istarts_with(wanted, "vicetuner"))
        return match_stem_prefix(cand, "vicetuner");
    if (str_istarts_with(wanted, "pldmgr"))
        return match_stem_prefix(cand, "pldmgr");
    if (str_istarts_with(wanted, "leonidaloader"))
        return is_leonida_loader_name(cand);

    /* Generic stem fallback: strip ".elf" from wanted and require boundary. */
    size_t wlen = strlen(wanted);
    if (wlen > 4 && str_iends_with(wanted, ".elf")) {
        char stem[128];
        size_t copy = wlen - 4;
        if (copy >= sizeof(stem)) copy = sizeof(stem) - 1;
        memcpy(stem, wanted, copy);
        stem[copy] = '\0';
        return match_stem_prefix(cand, stem);
    }
    return 0;
}

static int check_pldmgr_leaf_dir(const char *leaf_dir, const char *wanted,
                                 char *best_path, size_t best_len,
                                 char *best_name, size_t best_name_len) {
    char meta_path[512];
    int mn = snprintf(meta_path, sizeof(meta_path), "%s/meta.json", leaf_dir);
    FILE *mf = (mn > 0 && (size_t)mn < sizeof(meta_path)) ? fopen(meta_path, "rb") : NULL;
    if (mf) {
        char mbuf[2048];
        size_t n = fread(mbuf, 1, sizeof(mbuf) - 1, mf);
        fclose(mf);
        mbuf[n] = '\0';
        char mfile[128];
        if (extract_json_string(mbuf, "filename", mfile, sizeof(mfile)) &&
            payload_stem_matches(wanted, mfile)) {
            char cand_path[768];
            int cn = snprintf(cand_path, sizeof(cand_path), "%s/%s", leaf_dir, mfile);
            if (cn > 0 && (size_t)cn < sizeof(cand_path) && (size_t)cn < best_len &&
                validate_elf_header_file(cand_path) == 0) {
                memcpy(best_path, cand_path, (size_t)cn + 1);
                if (best_name && best_name_len > 0) {
                    size_t mlen = strlen(mfile);
                    if (mlen < best_name_len)
                        memcpy(best_name, mfile, mlen + 1);
                }
                return 1;
            }
        }
    }

    DIR *dp = opendir(leaf_dir);
    if (!dp)
        return 0;
    int found = 0;
    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        const char *name = ent->d_name;
        if (!payload_stem_matches(wanted, name))
            continue;
        size_t nlen = strlen(name);
        if (nlen >= best_name_len)
            continue;
        char cand_path[768];
        int cn = snprintf(cand_path, sizeof(cand_path), "%s/%s", leaf_dir, name);
        if (cn < 0 || (size_t)cn >= sizeof(cand_path) || (size_t)cn >= best_len)
            continue;
        if (validate_elf_header_file(cand_path) != 0)
            continue;
        if (!best_name[0] || strcmp(name, best_name) > 0) {
            memcpy(best_path, cand_path, (size_t)cn + 1);
            memcpy(best_name, name, nlen + 1);
            found = 1;
        }
    }
    closedir(dp);
    return found;
}

static int scan_pldmgr_parent(const char *parent_dir, const char *wanted,
                              int skip_local_repo,
                              char *out_path, size_t out_len,
                              char *out_name, size_t out_name_len) {
    DIR *dp = opendir(parent_dir);
    if (!dp)
        return 0;
    char best_path[768] = {0};
    char best_name[128] = {0};
    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        const char *dname = ent->d_name;
        if (dname[0] == '.')
            continue;
        if (skip_local_repo && (strcmp(dname, "local") == 0 || strcmp(dname, "repo") == 0))
            continue;
        char sub[384];
        int sn = snprintf(sub, sizeof(sub), "%s/%s", parent_dir, dname);
        if (sn < 0 || (size_t)sn >= sizeof(sub))
            continue;
        struct stat st;
        if (stat(sub, &st) != 0 || !S_ISDIR(st.st_mode))
            continue;
        char leaf_path[768] = {0};
        char leaf_name[128] = {0};
        if (check_pldmgr_leaf_dir(sub, wanted, leaf_path, sizeof(leaf_path),
                                  leaf_name, sizeof(leaf_name))) {
            if (!best_name[0] || strcmp(leaf_name, best_name) > 0) {
                memcpy(best_path, leaf_path, strlen(leaf_path) + 1);
                memcpy(best_name, leaf_name, strlen(leaf_name) + 1);
            }
        }
    }
    closedir(dp);
    size_t bplen = strlen(best_path);
    if (bplen == 0 || bplen >= out_len)
        return 0;
    memcpy(out_path, best_path, bplen + 1);
    if (out_name && out_name_len > 0) {
        size_t bnlen = strlen(best_name);
        if (bnlen >= out_name_len)
            return 0;
        memcpy(out_name, best_name, bnlen + 1);
    }
    return 1;
}

/* Resolve a profile payload ELF:
 * 1) /data/vice_machine/payloads/<wanted> (primary, exact)
 * 2) /data/pldmgr/payloads/ (local, top-level, and repo subdirs; read-only fallback)
 * Strictly isolated to Vice Machine and Payload Manager directories. */
static int resolve_payload_path(const char *wanted, char *out_path, size_t out_len,
                                char *out_name, size_t out_name_len,
                                int *out_from_pldmgr) {
    if (out_from_pldmgr) *out_from_pldmgr = 0;
    if (!wanted || !is_safe_filename(wanted))
        return 0;

    char direct[320];
    int dn = snprintf(direct, sizeof(direct), "%s/payloads/%s", VMCH_DATA_DIR, wanted);
    if (dn > 0 && (size_t)dn < sizeof(direct) && (size_t)dn < out_len &&
        validate_elf_header_file(direct) == 0) {
        size_t wlen = strlen(wanted);
        if (out_name && out_name_len > 0 && wlen >= out_name_len)
            return 0;
        memcpy(out_path, direct, (size_t)dn + 1);
        if (out_name && out_name_len > 0)
            memcpy(out_name, wanted, wlen + 1);
        return 1;
    }

    char found_name[128] = {0};
    if (scan_pldmgr_parent(VMCH_PLDMGR_PAYLOADS_DIR "/local", wanted, 0,
                           out_path, out_len, found_name, sizeof(found_name)) ||
        scan_pldmgr_parent(VMCH_PLDMGR_PAYLOADS_DIR, wanted, 1,
                           out_path, out_len, found_name, sizeof(found_name)) ||
        scan_pldmgr_parent(VMCH_PLDMGR_PAYLOADS_DIR "/repo", wanted, 0,
                           out_path, out_len, found_name, sizeof(found_name))) {
        if (out_name && out_name_len > 0) {
            size_t flen = strlen(found_name);
            if (flen >= out_name_len)
                return 0;
            memcpy(out_name, found_name, flen + 1);
        }
        if (out_from_pldmgr) *out_from_pldmgr = 1;
        return 1;
    }
    return 0;
}

/* Resolve Leonida loader ELF: prefer config.json 'leonida_elf' in
 * /data/vice_machine/payloads/, then newest LeonidaLoader*.elf there,
 * then fallback to /data/pldmgr/payloads/ (e.g. local/leonida/). */
static int resolve_leonida_elf(const char *configured, char *out_path, size_t out_len,
                               char *out_name, size_t out_name_len) {
    char path[512];
    if (configured && configured[0] && is_safe_filename(configured)) {
        int pn = snprintf(path, sizeof(path), "%s/payloads/%s", VMCH_DATA_DIR, configured);
        if (pn > 0 && (size_t)pn < sizeof(path) && (size_t)pn < out_len &&
            validate_elf_header_file(path) == 0) {
            size_t clen = strlen(configured);
            if (out_name && out_name_len > 0 && clen >= out_name_len)
                return 0;
            memcpy(out_path, path, (size_t)pn + 1);
            if (out_name && out_name_len > 0)
                memcpy(out_name, configured, clen + 1);
            return 1;
        }
    }

    char dir_path[256];
    snprintf(dir_path, sizeof(dir_path), "%s/payloads", VMCH_DATA_DIR);
    DIR *dp = opendir(dir_path);
    if (dp) {
        char best[128] = {0};
        struct dirent *ent;
        while ((ent = readdir(dp)) != NULL) {
            const char *name = ent->d_name;
            if (!is_safe_filename(name) || !is_leonida_loader_name(name) || is_backup_elf_name(name))
                continue;
            size_t nlen = strlen(name);
            if (nlen >= sizeof(best))
                continue;
            int pn = snprintf(path, sizeof(path), "%s/%s", dir_path, name);
            if (pn < 0 || (size_t)pn >= sizeof(path))
                continue;
            if (validate_elf_header_file(path) != 0)
                continue;
            if (!best[0] || strcmp(name, best) > 0) {
                memcpy(best, name, nlen + 1);
            }
        }
        closedir(dp);
        if (best[0]) {
            int on = snprintf(out_path, out_len, "%s/%s", dir_path, best);
            if (on < 0 || (size_t)on >= out_len)
                return 0;
            if (out_name && out_name_len > 0) {
                size_t blen = strlen(best);
                if (blen >= out_name_len)
                    return 0;
                memcpy(out_name, best, blen + 1);
            }
            return 1;
        }
    }

    int from_pldmgr = 0;
    return resolve_payload_path("LeonidaLoader.elf", out_path, out_len,
                                out_name, out_name_len, &from_pldmgr);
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
        "ftpsrv", "kstuff", "onionhen", "pldmgr", "ps5debug", "vicetuner", "vicefx", "wheelpad"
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
static int wait_for_vicefx_ready(int timeout_sec, int wait_live);
static void snapshot_qssr_log(void);
static int wait_for_qssr_ready(int timeout_sec);
static void launch_title_uri(const char *title_id);

static void handle_profile_directive(const char *line, int *no_auto_launch,
                                     int *launched_early, int *post_aborted,
                                     char *launch_title, size_t title_len,
                                     int has_leonida) {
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
            snprintf(launch_title, title_len, "%.16s", arg);
        }
        if (!*launched_early && launch_title[0]) {
            uint64_t t_snap = mono_ms();
            snapshot_vfx_status();
            snapshot_qssr_log();
            uint64_t dt_snap = mono_ms() - t_snap;
            vmch_notify("Vice Machine: abriendo %s...", launch_title);
            uint64_t dt_notify = mono_ms() - t_snap - dt_snap;
            run_log_fast("launch-now prep snap=%llums notify=%llums",
                         (unsigned long long)dt_snap, (unsigned long long)dt_notify);
            launch_title_uri(launch_title);
            *launched_early = 1;
        }
        return;
    }

    if (strncmp(p, "@wait-qssr", 10) == 0 &&
        (p[10] == '\0' || isspace((unsigned char)p[10]))) {
        const char *arg = p + 10;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        int sec = *arg ? atoi(arg) : 180;
        int wrc = wait_for_qssr_ready(sec);
        if (wrc != 0) {
            if (wrc == -1)
                vmch_notify_err("Vice Machine: timeout esperando QSSR 3D (post-launch omitido)");
            *post_aborted = 1;
        }
        return;
    }

    if (strncmp(p, "@wait-vicefx-live", 17) == 0 &&
        (p[17] == '\0' || isspace((unsigned char)p[17]))) {
        const char *arg = p + 17;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        int sec = *arg ? atoi(arg) : 180;
        int wrc = wait_for_vicefx_ready(sec, 1);
        if (wrc != 0) {
            if (wrc == -1)
                vmch_notify_err("Vice Machine: timeout esperando ViceFX 3D (post-launch omitido)");
            *post_aborted = 1;
        }
        return;
    }

    if (strncmp(p, "@wait-vicefx", 12) == 0 &&
        (p[12] == '\0' || isspace((unsigned char)p[12]))) {
        const char *arg = p + 12;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        int sec = *arg ? atoi(arg) : 180;
        int wrc = wait_for_vicefx_ready(sec, has_leonida);
        if (wrc != 0) {
            if (wrc == -1)
                vmch_notify_err("Vice Machine: timeout esperando ViceFX (post-launch omitido)");
            *post_aborted = 1;
        }
        return;
    }

    if (strncmp(p, "@launch", 7) == 0 && isspace((unsigned char)p[7])) {
        const char *arg = p + 7;
        while (*arg && isspace((unsigned char)*arg))
            arg++;
        if (is_safe_title_id(arg)) {
            snprintf(launch_title, title_len, "%.16s", arg);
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

/* Locate a JSON key token `"key"` followed by optional whitespace and `:`,
 * ignoring matches that occur inside string values. */
static const char *find_json_value(const char *json, const char *key) {
    char pattern[96];
    size_t pat_len = (size_t)snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = json;
    while (p && (p = strstr(p, pattern)) != NULL) {
        const char *q = p + pat_len;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q == ':') {
            q++;
            while (*q && isspace((unsigned char)*q)) q++;
            return q;
        }
        p += pat_len;
    }
    return NULL;
}

static int extract_json_string(const char *json, const char *key, char *out, size_t out_len) {
    const char *p = find_json_value(json, key);
    if (!p || *p != '"')
        return 0;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_len) {
        if (*p == '\\' && p[1])
            p++;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static int extract_json_int(const char *json, const char *key, int fallback) {
    const char *p = find_json_value(json, key);
    if (!p || (!isdigit((unsigned char)*p) && *p != '-'))
        return fallback;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    return (end && end != p) ? (int)v : fallback;
}

static int extract_json_bool(const char *json, const char *key, int fallback) {
    const char *p = find_json_value(json, key);
    if (!p)
        return fallback;
    if (strncmp(p, "true", 4) == 0)
        return 1;
    if (strncmp(p, "false", 5) == 0)
        return 0;
    if (isdigit((unsigned char)*p))
        return atoi(p) != 0;
    return fallback;
}

static void load_config(char *default_profile, size_t prof_len,
                        char *launch_title, size_t title_len,
                        char *leonida_elf, size_t leonida_len,
                        int *launch_delay_sec,
                        int *fan_target_c,
                        int *skip_hen) {
    snprintf(default_profile, prof_len, "01_qssr_clean.txt");
    snprintf(launch_title, title_len, "PPSA38500");
    snprintf(leonida_elf, leonida_len, "LeonidaLoader_v0.8.elf");
    *launch_delay_sec = 0;
    if (fan_target_c) *fan_target_c = VMCH_FAN_DEFAULT_C;
    if (skip_hen) *skip_hen = 0;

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
        snprintf(launch_title, title_len, "%.16s", tmp);
    }
    if (extract_json_string(buf, "leonida_elf", tmp, sizeof(tmp)) && is_safe_filename(tmp)) {
        snprintf(leonida_elf, leonida_len, "%s", tmp);
    }
    int delay = extract_json_int(buf, "auto_launch_delay_sec", *launch_delay_sec);
    if (delay >= 0 && delay <= 30) {
        *launch_delay_sec = delay;
    }
    if (fan_target_c) {
        int ft = extract_json_int(buf, "fan_target_c", VMCH_FAN_DEFAULT_C);
        if (ft == 0 || (ft >= VMCH_FAN_MIN_C && ft <= VMCH_FAN_MAX_C)) {
            *fan_target_c = ft;
        }
    }
    if (skip_hen) {
        *skip_hen = extract_json_bool(buf, "skip_hen", 0);
    }
    g_quiet_notify = extract_json_bool(buf, "quiet_notify", 0);
    g_dev_mode = extract_json_bool(buf, "dev_mode", 0);
    g_qssr_gfx_trim = extract_json_bool(buf, "qssr_gfx_trim", 0);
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

static int parse_vfx_status_kv(const char *buf, int *out_base,
                               char *out_ups, size_t ups_len) {
    if (out_base) *out_base = 0;
    if (out_ups && ups_len > 0) out_ups[0] = '\0';
    if (!buf || !buf[0])
        return 0;

    int found = 0;
    const char *p = buf;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (strncmp(p, "base=", 5) == 0) {
            if (out_base && isdigit((unsigned char)p[5]))
                *out_base = atoi(p + 5);
            found = 1;
        } else if (strncmp(p, "ups=", 4) == 0) {
            const char *v = p + 4;
            size_t i = 0;
            while (v[i] && !isspace((unsigned char)v[i]) && i + 1 < ups_len) {
                out_ups[i] = v[i];
                i++;
            }
            if (out_ups && ups_len > 0) out_ups[i] = '\0';
            found = 1;
        }
        while (*p && !isspace((unsigned char)*p)) p++;
    }
    return found;
}

static int dir_exists_path(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}

/* Wait until ViceFX is ready before injecting post-launch payloads:
 * - wait_live == 0 (e.g. ps5debug-NG only): fresh ps5-lsfg-ok.txt (+4s) OR
 *   fresh ps5-fg-status.txt (+2s).
 * - wait_live == 1 (profiles with Leonida): wait until GTA VI is rendering
 *   live 3D frames (base > 0) AND FSR4 shader compilation has finished
 *   (ups=fsr4* when FSR4 flag is enabled, with a 25s live fallback) + 3s
 *   settle so Leonida v0.8 hooks never collide with ViceFX's resolution reset
 *   or Vulkan FSR4 shader compilation. */
static int wait_for_vicefx_ready(int timeout_sec, int wait_live) {
    if (timeout_sec < 5) timeout_sec = 5;
    if (timeout_sec > 300) timeout_sec = 300;
    if (!g_vfx_snap_taken) snapshot_vfx_status();

    int want_fsr4 = wait_live &&
                    (dir_exists_path("/data/viceFx/ps5-fg-upscaler-fsr4") ||
                     dir_exists_path("/data/viceFx/ps5-fg-upscaler-fsr4full"));
    int ok_seen = 0;
    int saw_game_running = 0;
    int game_gone_polls = 0;
    uint64_t first_live_ms = 0;

    run_log("wait-vicefx start timeout=%ds live=%d want_fsr4=%d before_status_mtime=%lld before_ok_mtime=%lld",
            timeout_sec, wait_live, want_fsr4,
            (long long)g_vfx_before_mtime, (long long)g_vfx_ok_before_mtime);
    uint64_t deadline = mono_ms() + (uint64_t)timeout_sec * 1000ULL;
    char cur_buf[256];
    cur_buf[0] = '\0';
    while (mono_ms() < deadline) {
        uint64_t now = mono_ms();
        int running_app = sceSystemServiceGetAppIdOfRunningBigApp();
        if (running_app > 0) {
            saw_game_running = 1;
            game_gone_polls = 0;
        } else if (saw_game_running) {
            game_gone_polls++;
            if (game_gone_polls >= 4) {
                run_log("wait-vicefx abort: game exited before ready");
                return -2;
            }
        }
        time_t cur_mtime = 0;
        if (read_vfx_status_snap(&cur_mtime, cur_buf, sizeof(cur_buf))) {
            int changed = (cur_mtime != g_vfx_before_mtime) ||
                          (strcmp(cur_buf, g_vfx_before_snap) != 0);
            if (changed && has_vfx_v1_token(cur_buf)) {
                if (!wait_live) {
                    run_log("wait-vicefx ready via status mtime=%lld (settling 2s)",
                            (long long)cur_mtime);
                    usleep(2000000);
                    return 0;
                }
                int base_val = 0;
                char ups[24];
                parse_vfx_status_kv(cur_buf, &base_val, ups, sizeof(ups));
                if (base_val > 0) {
                    if (first_live_ms == 0) {
                        first_live_ms = now;
                        run_log("wait-vicefx-live: 3D active base=%d ups=%s", base_val, ups);
                    }
                    int fsr4_ready = (strncmp(ups, "fsr4", 4) == 0);
                    int fallback_ready = (now - first_live_ms >= 25000ULL);
                    if (!want_fsr4 || fsr4_ready || fallback_ready) {
                        run_log("wait-vicefx-live ready base=%d ups=%s fallback=%d (settling 3s)",
                                base_val, ups, (!fsr4_ready && want_fsr4) ? 1 : 0);
                        usleep(3000000);
                        return 0;
                    }
                }
            }
        }
        time_t ok_mtime = 0;
        if (read_vfx_ok_mtime(&ok_mtime) && ok_mtime != g_vfx_ok_before_mtime) {
            if (!wait_live) {
                run_log("wait-vicefx ready via ps5-lsfg-ok mtime=%lld (settling 4s)",
                        (long long)ok_mtime);
                usleep(4000000);
                return 0;
            }
            if (!ok_seen) {
                ok_seen = 1;
                run_log("wait-vicefx-live: module ok mtime=%lld, waiting for 3D world%s...",
                        (long long)ok_mtime, want_fsr4 ? " + ups=fsr4" : "");
            }
        }
        usleep(500000);
    }
    run_log("wait-vicefx timeout after %ds last_status=\"%.96s\"", timeout_sec, cur_buf);
    return -1;
}

static int is_udp_loopback_bound(uint16_t port);

static const char *resolve_qssr_log_path(void) {
    struct stat st;
    if (stat(VMCH_QSSR_LOG_PATH, &st) == 0)
        return VMCH_QSSR_LOG_PATH;
    if (stat(VMCH_QSSR_ALT_LOG_PATH, &st) == 0)
        return VMCH_QSSR_ALT_LOG_PATH;
    return VMCH_QSSR_LOG_PATH;
}

static void snapshot_qssr_log(void) {
    struct stat st;
    const char *path = resolve_qssr_log_path();
    g_qssr_log_before_size = (stat(path, &st) == 0 && st.st_size > 0) ? st.st_size : 0;
    g_qssr_snap_taken = 1;
}

/* Wait until VI.QSSR activates in live 3D ("QSSR: active") before launching
 * ps5debug-NG + LeonidaLoader so ps5debug never sits idle/times out across
 * GTA VI's 25-30s loading screen and Leonida injects directly into story mode. */
static int wait_for_qssr_ready(int timeout_sec) {
    if (timeout_sec < 10) timeout_sec = 10;
    if (timeout_sec > 300) timeout_sec = 300;
    if (!g_qssr_snap_taken)
        snapshot_qssr_log();

    if (!is_process_running("VI.QSSR") && !is_udp_loopback_bound(VMCH_VI_QSSR_UDP_PORT)) {
        run_log("wait-qssr skip: VI.QSSR not active (settling 8s)");
        usleep(8000000);
        return 0;
    }

    const size_t cap = 8192;
    char *buf = (char *)malloc(cap + 1);
    if (!buf)
        return -1;

    int saw_game_running = 0;
    int game_gone_polls = 0;
    uint64_t upscaling_ready_ms = 0;
    uint64_t deadline = mono_ms() + (uint64_t)timeout_sec * 1000ULL;

    run_log("wait-qssr start timeout=%ds before_size=%lld",
            timeout_sec, (long long)g_qssr_log_before_size);

    while (mono_ms() < deadline) {
        uint64_t now = mono_ms();
        int running_app = sceSystemServiceGetAppIdOfRunningBigApp();
        if (running_app > 0) {
            saw_game_running = 1;
            game_gone_polls = 0;
        } else if (saw_game_running) {
            game_gone_polls++;
            if (game_gone_polls >= 4) {
                run_log("wait-qssr abort: game exited before ready");
                free(buf);
                return -2;
            }
        }

        const char *path = resolve_qssr_log_path();
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size > 0) {
            off_t scan_off = (st.st_size < g_qssr_log_before_size) ? 0 : g_qssr_log_before_size;
            if (st.st_size > scan_off) {
                off_t delta = st.st_size - scan_off;
                if ((size_t)delta > cap) {
                    scan_off = st.st_size - (off_t)cap;
                    delta = (off_t)cap;
                }
                FILE *f = fopen(path, "rb");
                if (f) {
                    if (scan_off > 0)
                        (void)fseeko(f, scan_off, SEEK_SET);
                    size_t n = fread(buf, 1, (size_t)delta, f);
                    fclose(f);
                    buf[n] = '\0';

                    if (strstr(buf, "QSSR: active") != NULL) {
                        run_log("wait-qssr ready: QSSR active (settling 3s)");
                        free(buf);
                        usleep(3000000);
                        return 0;
                    }
                    if (upscaling_ready_ms == 0 &&
                        strstr(buf, "Display > Upscaling ready") != NULL) {
                        upscaling_ready_ms = now;
                        run_log("wait-qssr: upscaling menu ready, waiting for 3D QSSR active...");
                    }
                    if (upscaling_ready_ms > 0 && (now - upscaling_ready_ms) >= 25000ULL) {
                        run_log("wait-qssr ready via fallback (upscaling ready +25s, settling 3s)");
                        free(buf);
                        usleep(3000000);
                        return 0;
                    }
                }
            }
        }
        usleep(500000);
    }

    free(buf);
    run_log("wait-qssr timeout after %ds", timeout_sec);
    return -1;
}

static char *read_text_file_alloc(const char *path, size_t max_bytes) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size <= 0 || (size_t)st.st_size > max_bytes) {
        fclose(f);
        return NULL;
    }
    size_t sz = (size_t)st.st_size;
    char *buf = (char *)malloc(sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, sz, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static pid_t find_game_pid_by_title(const char *title_id) {
    if (!title_id || !title_id[0])
        return -1;
    size_t tlen = strlen(title_id);
    if (tlen < 4 || tlen > 16)
        return -1;
    pid_t mypid = getpid();
    size_t buf_size = 0;
    uint8_t *buf = vmch_sysctl_proc_all(&buf_size);
    if (!buf)
        return -1;

    pid_t found = -1;
    const uint8_t *end = buf + buf_size;
    for (const uint8_t *ptr = buf; ptr + 4 <= end;) {
        int ki_structsize = 0;
        memcpy(&ki_structsize, ptr, sizeof(ki_structsize));
        if (ki_structsize < 467 || ptr + ki_structsize > end)
            break;
        pid_t ki_pid = 0;
        memcpy(&ki_pid, ptr + 72, sizeof(ki_pid));
        ptr += ki_structsize;

        if (ki_pid <= 1 || ki_pid == mypid)
            continue;
        uint8_t info[0x100];
        memset(info, 0, sizeof(info));
        if (sceKernelGetAppInfo(ki_pid, info) != 0)
            continue;
        for (size_t i = 0; i + tlen <= sizeof(info); i++) {
            if (memcmp(info + i, title_id, tlen) == 0 &&
                (i + tlen == sizeof(info) || !isalnum((unsigned char)info[i + tlen]))) {
                found = ki_pid;
                break;
            }
        }
        if (found > 1)
            break;
    }
    free(buf);
    return found;
}

/* Verify eboot.bin .text at 0x400000 is mapped and readable via mdbg_copyout
 * using double-fill sentinels (0x5A / 0xA5): on PS5, 0x400000 holds executable
 * machine code (not the ELF header), and FW >=14.00 execute-only pages leave
 * the output buffer untouched while returning 0. */
static int is_eboot_text_ready(pid_t pid) {
    uint8_t b1[16], b2[16];
    memset(b1, 0x5a, sizeof(b1));
    memset(b2, 0xa5, sizeof(b2));
    if (mdbg_copyout(pid, (intptr_t)VMCH_XML_MIN_ADDR, b1, sizeof(b1)) != 0 ||
        mdbg_copyout(pid, (intptr_t)VMCH_XML_MIN_ADDR, b2, sizeof(b2)) != 0) {
        return 0;
    }
    if (memcmp(b1, b2, sizeof(b1)) != 0)
        return 0;
    for (size_t i = 0; i < sizeof(b1); i++) {
        if (b1[i] != 0)
            return 1;
    }
    return 0;
}

static void read_app_content_version(const char *title_id, char *out, size_t out_len) {
    if (!out || out_len == 0)
        return;
    out[0] = '\0';
    if (!title_id || !is_safe_title_id(title_id))
        return;
    static const char *const roots[] = {
        "/user/appmeta",
        "/system_data/priv/appmeta"
    };
    for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
        char path[160];
        int pn = snprintf(path, sizeof(path), "%s/%.16s/param.json", roots[i], title_id);
        if (pn <= 0 || (size_t)pn >= sizeof(path))
            continue;
        char *json = read_text_file_alloc(path, 65536);
        if (!json)
            continue;
        int ok = extract_json_string(json, "contentVersion", out, out_len);
        free(json);
        if (ok && out[0])
            return;
    }
}

static int ps5_proc_copyin_pages(pid_t pid, uint64_t addr, const uint8_t *bytes, size_t len) {
    /* Split at 4 KiB page boundaries to avoid the PS5 Payload SDK v0.42-v0.50
     * kernel_proc_copyin cross-page length bug while safely patching R/X .text. */
    const uint8_t *p = bytes;
    while (len > 0) {
        size_t chunk = 0x1000u - (size_t)(addr & 0xfffu);
        if (chunk > len)
            chunk = len;
        if (kernel_proc_copyin(pid, p, (intptr_t)addr, chunk) != 0)
            return -1;
        addr += chunk;
        p += chunk;
        len -= chunk;
    }
    return 0;
}

static int ps5_mdbg_patch_write_cb(void *ctx, uint64_t addr, const uint8_t *bytes, size_t len) {
    pid_t pid = *(const pid_t *)ctx;
    if (pid <= 1 || !bytes || len == 0 || len > VMCH_XML_MAX_LINE_BYTES)
        return -1;
    uint8_t cur[VMCH_XML_MAX_LINE_BYTES];
    if (mdbg_copyout(pid, (intptr_t)addr, cur, len) != 0)
        return -1;
    if (memcmp(cur, bytes, len) == 0)
        return 0;
    if (ps5_proc_copyin_pages(pid, addr, bytes, len) != 0) {
        if (mdbg_copyin(pid, bytes, (intptr_t)addr, len) != 0)
            return -1;
    }
    if (mdbg_copyout(pid, (intptr_t)addr, cur, len) != 0 || memcmp(cur, bytes, len) != 0)
        return -1;
    return 0;
}

static int copy_file_stream(const char *src_path, const char *dst_path, mode_t mode) {
    FILE *in = fopen(src_path, "rb");
    if (!in)
        return -1;
    FILE *out = fopen(dst_path, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    int ok = 1;
    size_t n;
    while ((n = fread(g_stream_buf, 1, sizeof(g_stream_buf), in)) > 0) {
        if (fwrite(g_stream_buf, 1, n, out) != n) {
            ok = 0;
            break;
        }
    }
    if (ferror(in))
        ok = 0;
    if (fclose(out) != 0)
        ok = 0;
    fclose(in);
    if (!ok) {
        unlink(dst_path);
        return -1;
    }
    chmod(dst_path, mode);
    return 0;
}

/* Native QSSR sandbox bridge: VI.QSSR instructs eboot.bin to call
 * sceKernelLoadStartModule("/data/VI-QSSR/libScePsmlMfsr2b.prx") inside the
 * game's sandbox (/mnt/sandbox/<TITLE_ID>_000/), which fails with 0x80020002
 * (ENOENT) unless /data/VI-QSSR/ exists in the sandbox tmpfs. Copying the PRX
 * right after sceLncUtilLaunchApp() resolves 0x80020002 cleanly with zero
 * extra daemons and auto-cleans when the game exits. */
static int is_udp_loopback_bound(uint16_t port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(port);
    int rc = bind(fd, (struct sockaddr *)&sa, sizeof(sa));
    int occupied = (rc < 0 && errno == EADDRINUSE);
    close(fd);
    return occupied;
}

static int str_ieq_n(const char *a, size_t alen, const char *b) {
    if (!a || !b || strlen(b) != alen)
        return 0;
    for (size_t i = 0; i < alen; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return 0;
    }
    return 1;
}

static int is_qssr_leonida_conflict_key(const char *key, size_t key_len) {
    static const char *const keys[] = {
        "1080p",
        "720p",
        "PS5 preset on PS5 Pro with TAA",
        "PS5 preset on PS5 Pro with PSSR",
        "PSSR auto exposure",
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (str_ieq_n(key, key_len, keys[i]))
            return 1;
    }
    return 0;
}

/* VI.QSSR skips activation (le_conflict) if Leonida Enhanced Edition has
 * 1080p/720p or PS5 Pro preset overrides enabled in /data/leonida-ee/settings.txt.
 * Reset any conflicting entries to 0 atomically (zero writes when already clean). */
static int sanitize_leonida_settings_for_qssr(const char *settings_path) {
    if (!settings_path || !settings_path[0])
        return 0;
    char *content = read_text_file_alloc(settings_path, 65536);
    if (!content)
        return 0;

    size_t cap = strlen(content) + 256;
    char *out = (char *)malloc(cap);
    if (!out) {
        free(content);
        return -1;
    }
    size_t out_len = 0;
    int fixed = 0;

    const char *p = content;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n')
            eol++;
        size_t raw_len = (size_t)(eol - p);
        int has_nl = (*eol == '\n');
        int has_cr = (raw_len > 0 && p[raw_len - 1] == '\r');
        size_t line_len = has_cr ? (raw_len - 1) : raw_len;

        const char *trim = p;
        while (trim < p + line_len && (*trim == ' ' || *trim == '\t'))
            trim++;
        const char *eq = NULL;
        if (trim < p + line_len && *trim != '#') {
            for (const char *q = trim; q < p + line_len; q++) {
                if (*q == '=') {
                    eq = q;
                    break;
                }
            }
        }

        int rewrite = 0;
        const char *key_start = trim;
        size_t key_len = 0;
        if (eq) {
            const char *ke = eq;
            while (ke > key_start && (ke[-1] == ' ' || ke[-1] == '\t'))
                ke--;
            key_len = (size_t)(ke - key_start);
            if (is_qssr_leonida_conflict_key(key_start, key_len)) {
                const char *vs = eq + 1;
                while (vs < p + line_len && (*vs == ' ' || *vs == '\t'))
                    vs++;
                const char *ve = vs;
                while (ve < p + line_len && *ve != ' ' && *ve != '\t' && *ve != '#')
                    ve++;
                size_t vlen = (size_t)(ve - vs);
                if (vlen > 0 && !str_ieq_n(vs, vlen, "0") && !str_ieq_n(vs, vlen, "off")) {
                    rewrite = 1;
                    fixed++;
                }
            }
        }

        size_t need = (rewrite ? (key_len + 2) : line_len) + (size_t)has_cr + (size_t)has_nl + 1;
        if (out_len + need > cap) {
            size_t new_cap = (cap + need) * 2;
            char *grown = (char *)realloc(out, new_cap);
            if (!grown) {
                free(out);
                free(content);
                return -1;
            }
            out = grown;
            cap = new_cap;
        }
        if (rewrite) {
            memcpy(out + out_len, key_start, key_len);
            out_len += key_len;
            out[out_len++] = '=';
            out[out_len++] = '0';
        } else if (line_len > 0) {
            memcpy(out + out_len, p, line_len);
            out_len += line_len;
        }
        if (has_cr)
            out[out_len++] = '\r';
        if (has_nl)
            out[out_len++] = '\n';

        p = has_nl ? (eol + 1) : eol;
    }
    out[out_len] = '\0';
    free(content);

    if (fixed == 0) {
        free(out);
        return 0;
    }

    char tmp_path[512];
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", settings_path);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp_path)) {
        free(out);
        return -1;
    }
    FILE *f = fopen(tmp_path, "wb");
    if (!f) {
        free(out);
        return -1;
    }
    int ok = (fwrite(out, 1, out_len, f) == out_len);
    if (ok && (fflush(f) != 0 || fsync(fileno(f)) != 0))
        ok = 0;
    if (fclose(f) != 0)
        ok = 0;
    free(out);
    if (!ok) {
        unlink(tmp_path);
        return -1;
    }
    chmod(tmp_path, 0666);
    if (rename(tmp_path, settings_path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return fixed;
}

static void stage_qssr_prx_in_sandbox(const char *title_id) {
    if (!title_id || !is_safe_title_id(title_id))
        return;
    if (!is_process_running("VI.QSSR") && !is_udp_loopback_bound(VMCH_VI_QSSR_UDP_PORT))
        return;

    static const char *const rel_dirs[] = { "VI-QSSR", "QSSR" };
    const char *src_rel = NULL;
    char src_path[128] = {0};
    struct stat src_st;
    memset(&src_st, 0, sizeof(src_st));
    for (size_t i = 0; i < sizeof(rel_dirs) / sizeof(rel_dirs[0]); i++) {
        int sn = snprintf(src_path, sizeof(src_path), "/data/%s/libScePsmlMfsr2b.prx", rel_dirs[i]);
        if (sn > 0 && (size_t)sn < sizeof(src_path) &&
            stat(src_path, &src_st) == 0 && src_st.st_size >= 64) {
            src_rel = rel_dirs[i];
            break;
        }
    }
    if (!src_rel)
        return;

    char sb_root[96];
    int rn = snprintf(sb_root, sizeof(sb_root), "/mnt/sandbox/%.16s_000", title_id);
    if (rn <= 0 || (size_t)rn >= sizeof(sb_root))
        return;

    uint64_t t0 = mono_ms();
    int ready = 0;
    while (mono_ms() < t0 + 5000ULL) {
        if (dir_exists_path(sb_root)) {
            ready = 1;
            break;
        }
        usleep(20000);
    }
    if (!ready) {
        run_log("qssr_sandbox skip: %s not ready", sb_root);
        return;
    }

    char d1[128], d2[160], dst[224], dst_tmp[256];
    int n1 = snprintf(d1, sizeof(d1), "%s/data", sb_root);
    int n2 = snprintf(d2, sizeof(d2), "%s/data/%s", sb_root, src_rel);
    int n3 = snprintf(dst, sizeof(dst), "%s/data/%s/libScePsmlMfsr2b.prx", sb_root, src_rel);
    if (n1 <= 0 || (size_t)n1 >= sizeof(d1) || n2 <= 0 || (size_t)n2 >= sizeof(d2) ||
        n3 <= 0 || (size_t)n3 >= sizeof(dst)) {
        return;
    }
    int n4 = snprintf(dst_tmp, sizeof(dst_tmp), "%s.tmp", dst);
    if (n4 <= 0 || (size_t)n4 >= sizeof(dst_tmp))
        return;

    struct stat dst_st;
    if (stat(dst, &dst_st) == 0 && dst_st.st_size == src_st.st_size) {
        run_log("qssr_sandbox skip: already staged dst=%s bytes=%lld",
                dst, (long long)dst_st.st_size);
        return;
    }

    mkdir(d1, 0755);
    mkdir(d2, 0755);
    int rc = copy_file_stream(src_path, dst_tmp, 0755);
    if (rc == 0 && rename(dst_tmp, dst) != 0) {
        unlink(dst_tmp);
        rc = -1;
    }
    run_log("qssr_sandbox stage src=%s dst=%s rc=%d dt=%llums",
            src_path, dst, rc, (unsigned long long)(mono_ms() - t0));
}

/* Lightweight one-shot XML game patcher (0 resident RAM): runs only when
 * OnionHEN is NOT active, reading /data/vice_machine/patches/ or read-only
 * /data/OnionHEN/patches/, verifying TitleID + AppVer + mapped ELF header,
 * applying enabled writes via mdbg_copyin, and exiting cleanly. */
static void apply_native_xml_patches_if_needed(const char *title_id) {
    if (!title_id || !is_safe_title_id(title_id))
        return;
    if (is_process_running("onionhen") || is_udp_loopback_bound(VMCH_LEONIDA_EE_UDP_PORT)) {
        run_log_fast("xml_patch skip: external patcher active (onionhen/leonida-ee)");
        return;
    }

    static const char *const patch_roots[] = {
        VMCH_DATA_DIR "/patches",
        "/data/OnionHEN/patches"
    };
    char *state_json = NULL;
    char *xml_text = NULL;
    for (size_t i = 0; i < sizeof(patch_roots) / sizeof(patch_roots[0]); i++) {
        char st_path[192], xml_path[192];
        int sn = snprintf(st_path, sizeof(st_path), "%s/state/%.16s.json", patch_roots[i], title_id);
        int xn = snprintf(xml_path, sizeof(xml_path), "%s/xml/%.16s.xml", patch_roots[i], title_id);
        if (sn <= 0 || (size_t)sn >= sizeof(st_path) || xn <= 0 || (size_t)xn >= sizeof(xml_path))
            continue;
        state_json = read_text_file_alloc(st_path, 65536);
        xml_text = state_json ? read_text_file_alloc(xml_path, 262144) : NULL;
        if (state_json && xml_text)
            break;
        free(state_json); state_json = NULL;
        free(xml_text); xml_text = NULL;
    }
    if (!state_json || !xml_text) {
        free(state_json);
        free(xml_text);
        return;
    }
    if (!strstr(state_json, "true")) {
        free(state_json);
        free(xml_text);
        return;
    }

    uint64_t t0 = mono_ms();
    char content_ver[32] = {0};
    read_app_content_version(title_id, content_ver, sizeof(content_ver));

    /* Raise ucred to AUTHID_DEBUGGER so mdbg_copyout/mdbg_copyin succeed. */
    const uint64_t authid_dbg = UINT64_C(0x4800000000010003);
    pid_t self = getpid();
    if (kernel_get_ucred_authid(self) != authid_dbg) {
        uint8_t caps[16];
        memset(caps, 0xff, sizeof(caps));
        kernel_set_ucred_authid(self, authid_dbg);
        kernel_set_ucred_caps(self, caps);
    }

    pid_t game_pid = -1;
    uint64_t deadline = t0 + 12000ULL;
    while (mono_ms() < deadline) {
        pid_t cand = find_game_pid_by_title(title_id);
        if (cand > 1 && is_eboot_text_ready(cand)) {
            game_pid = cand;
            break;
        }
        usleep(40000);
    }

    if (game_pid <= 1) {
        run_log("xml_patch timeout waiting for %s eboot (ver=%s)", title_id, content_ver);
        free(state_json);
        free(xml_text);
        return;
    }

    VmchXmlPatchStats stats = {0, 0, 0};
    vmch_xml_apply_buffer(xml_text, state_json, content_ver, ps5_mdbg_patch_write_cb, &game_pid, &stats);
    uint64_t dt = mono_ms() - t0;
    run_log("xml_patch title=%s ver=%s pid=%d patches=%d writes=%d failed=%d dt=%llums",
            title_id, content_ver[0] ? content_ver : "?", (int)game_pid,
            stats.patches_matched, stats.lines_applied, stats.lines_failed,
            (unsigned long long)dt);

    free(state_json);
    free(xml_text);
}

/* Validate canonical aligned PS5 userland pointer + fwAdvancedGraphicsSettings fields
 * before performing any data write (zero risk of corrupting unrelated memory). */
static int is_valid_user_ptr64(uint64_t p) {
    return p >= 0x10000000ULL && p < 0x800000000000ULL && (p & 7ULL) == 0ULL;
}

static int is_valid_qssr_gfx_struct(uint32_t hdr, uint32_t bvh, uint32_t alpha,
                                    uint32_t grass, uint32_t ssro) {
    return hdr <= 1u && bvh <= 5u && alpha <= 5u && grass <= 5u &&
           ssro >= 1u && ssro <= 16u;
}

/* Optional one-shot imperceptible 3D trim for QSSR (PPSA38500 01.002.001, 0 resident RAM):
 * - BvhQuality=low (RVA 0x3f7444f, 12-byte strict signature verify + page-split write)
 * - ShadowGrassShadows=low (+0xd68), ShadowAlphaShadowQuality=low (+0xd60),
 *   SsroSampleCount=1 (+0xd7c), BvhQuality=low (+0xcbc & global 0xa919914).
 * Verified 0 overlap with VI.QSSR and Leonida EE; only runs when qssr_gfx_trim=true. */
static void apply_qssr_gfx_trim_if_needed(const char *title_id) {
    if (!g_qssr_gfx_trim || !title_id || strcmp(title_id, "PPSA38500") != 0)
        return;
    if (!is_process_running("VI.QSSR") && !is_udp_loopback_bound(VMCH_VI_QSSR_UDP_PORT))
        return;
    if (is_process_running("vicefx") || is_process_running("mvfg"))
        return;

    char content_ver[32] = {0};
    read_app_content_version(title_id, content_ver, sizeof(content_ver));
    if (strcmp(content_ver, "01.002.001") != 0) {
        run_log("qssr_gfx_trim skip: unsupported ver=%s", content_ver[0] ? content_ver : "?");
        return;
    }

    uint64_t t0 = mono_ms();
    const uint64_t authid_dbg = UINT64_C(0x4800000000010003);
    pid_t self = getpid();
    if (kernel_get_ucred_authid(self) != authid_dbg) {
        uint8_t caps[16];
        memset(caps, 0xff, sizeof(caps));
        kernel_set_ucred_authid(self, authid_dbg);
        kernel_set_ucred_caps(self, caps);
    }

    pid_t game_pid = -1;
    uint64_t deadline = t0 + 12000ULL;
    while (mono_ms() < deadline) {
        pid_t cand = find_game_pid_by_title(title_id);
        if (cand > 1 && is_eboot_text_ready(cand)) {
            game_pid = cand;
            break;
        }
        usleep(40000);
    }
    if (game_pid <= 1) {
        run_log("qssr_gfx_trim timeout waiting for %s eboot", title_id);
        return;
    }

    const uint64_t eboot_base = 0x400000ULL;
    /* 1. Strict 12-byte match for ApplySettings BvhQuality load + global 0xa919914 store */
    static const uint8_t bvh_orig[12] = {
        0x8b, 0x83, 0xbc, 0x0c, 0x00, 0x00,
        0x89, 0x05, 0xb9, 0x54, 0x9a, 0x06
    };
    static const uint8_t bvh_patch[6] = { 0x31, 0xc0, 0x90, 0x90, 0x90, 0x90 };
    uint8_t cur12[12];
    int bvh_text = 0;
    const uint64_t bvh_addr = eboot_base + 0x3f7444fULL;
    if (mdbg_copyout(game_pid, (intptr_t)bvh_addr, cur12, sizeof(cur12)) == 0) {
        if (memcmp(cur12, bvh_patch, 6) == 0 && memcmp(cur12 + 6, bvh_orig + 6, 6) == 0) {
            bvh_text = 1;
        } else if (memcmp(cur12, bvh_orig, sizeof(bvh_orig)) == 0) {
            if (ps5_proc_copyin_pages(game_pid, bvh_addr, bvh_patch, sizeof(bvh_patch)) == 0 &&
                mdbg_copyout(game_pid, (intptr_t)bvh_addr, cur12, sizeof(bvh_patch)) == 0 &&
                memcmp(cur12, bvh_patch, sizeof(bvh_patch)) == 0) {
                bvh_text = 1;
            }
        }
    }

    /* 2. Poll CSettingsManager pointer (*(*(base + 0xe76f510) + 8)) and write 4 data fields */
    int data_ok = 0;
    uint32_t old_bvh = 0, old_grass = 0, old_alpha = 0, old_ssro = 0;
    uint64_t data_deadline = mono_ms() + 10000ULL;
    while (mono_ms() < data_deadline) {
        if (find_game_pid_by_title(title_id) != game_pid)
            break;
        uint64_t p1 = 0, sbase = 0;
        if (mdbg_copyout(game_pid, (intptr_t)(eboot_base + 0xe76f510ULL), &p1, sizeof(p1)) == 0 &&
            is_valid_user_ptr64(p1) &&
            mdbg_copyout(game_pid, (intptr_t)(p1 + 8ULL), &sbase, sizeof(sbase)) == 0 &&
            is_valid_user_ptr64(sbase)) {
            uint32_t hdr = 99u;
            if (mdbg_copyout(game_pid, (intptr_t)(sbase + 0xc34ULL), &hdr, 4) == 0 &&
                mdbg_copyout(game_pid, (intptr_t)(sbase + 0xcbcULL), &old_bvh, 4) == 0 &&
                mdbg_copyout(game_pid, (intptr_t)(sbase + 0xd60ULL), &old_alpha, 4) == 0 &&
                mdbg_copyout(game_pid, (intptr_t)(sbase + 0xd68ULL), &old_grass, 4) == 0 &&
                mdbg_copyout(game_pid, (intptr_t)(sbase + 0xd7cULL), &old_ssro, 4) == 0 &&
                is_valid_qssr_gfx_struct(hdr, old_bvh, old_alpha, old_grass, old_ssro)) {
                uint32_t zero = 0u, one = 1u;
                int w = 0;
                if (ps5_proc_copyin_pages(game_pid, sbase + 0xcbcULL, (const uint8_t *)&zero, 4) == 0 ||
                    mdbg_copyin(game_pid, &zero, (intptr_t)(sbase + 0xcbcULL), 4) == 0) w++;
                if (ps5_proc_copyin_pages(game_pid, sbase + 0xd60ULL, (const uint8_t *)&zero, 4) == 0 ||
                    mdbg_copyin(game_pid, &zero, (intptr_t)(sbase + 0xd60ULL), 4) == 0) w++;
                if (ps5_proc_copyin_pages(game_pid, sbase + 0xd68ULL, (const uint8_t *)&zero, 4) == 0 ||
                    mdbg_copyin(game_pid, &zero, (intptr_t)(sbase + 0xd68ULL), 4) == 0) w++;
                if (ps5_proc_copyin_pages(game_pid, sbase + 0xd7cULL, (const uint8_t *)&one, 4) == 0 ||
                    mdbg_copyin(game_pid, &one,  (intptr_t)(sbase + 0xd7cULL), 4) == 0) w++;
                uint32_t g_bvh = 0u;
                if (mdbg_copyout(game_pid, (intptr_t)(eboot_base + 0xa919914ULL), &g_bvh, 4) == 0 &&
                    g_bvh >= 1u && g_bvh <= 5u) {
                    if (ps5_proc_copyin_pages(game_pid, eboot_base + 0xa919914ULL, (const uint8_t *)&zero, 4) != 0)
                        (void)mdbg_copyin(game_pid, &zero, (intptr_t)(eboot_base + 0xa919914ULL), 4);
                }
                if (w == 4)
                    data_ok = 1;
                break;
            }
        }
        usleep(100000);
    }

    run_log("qssr_gfx_trim pid=%d bvh_text=%d data=%d (bvh:%u->0 grass:%u->0 alpha:%u->0 ssro:%u->1) dt=%llums",
            (int)game_pid, bvh_text, data_ok,
            old_bvh, old_grass, old_alpha, old_ssro,
            (unsigned long long)(mono_ms() - t0));
}

static void launch_title_uri(const char *title_id) {
    if (!title_id || !title_id[0])
        return;

    uint64_t t0 = mono_ms();
    int user_prio = 256;
    sceUserServiceInitialize(&user_prio);

    int uid = 0;
    if (sceUserServiceGetForegroundUser(&uid) != 0 || uid <= 0) {
        if (sceUserServiceGetInitialUser(&uid) != 0 || uid <= 0) {
            uid = -1;
        }
    }
    uint64_t dt_user = mono_ms() - t0;

    LncAppParam param;
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.user_id = uid;
    param.app_opt = 0;
    param.crash_report = 0;
    param.check_flag = 0;

    if (is_process_running("VI.QSSR") || is_udp_loopback_bound(VMCH_VI_QSSR_UDP_PORT)) {
        int sfixed = sanitize_leonida_settings_for_qssr("/data/leonida-ee/settings.txt");
        if (sfixed != 0) {
            run_log("qssr_leonida sanitize rc=%d", sfixed);
        }
    }

    uint64_t t1 = mono_ms();
    int init_rc = sceLncUtilInitialize();
    uint64_t dt_init = mono_ms() - t1;
    uint64_t t2 = mono_ms();
    uint32_t app_id = sceLncUtilLaunchApp(title_id, NULL, &param);
    uint64_t dt_launch = mono_ms() - t2;
    sceLncUtilTerminate();

    run_log("launch title=%s uid=%d init_rc=0x%08x app_id=0x%08x (user=%llums init=%llums call=%llums)",
            title_id, uid, (uint32_t)init_rc, app_id,
            (unsigned long long)dt_user, (unsigned long long)dt_init, (unsigned long long)dt_launch);
    if ((int32_t)app_id <= 0) {
        vmch_notify_err("Vice Machine: no se pudo abrir %s (0x%08x)", title_id, app_id);
        return;
    }

    stage_qssr_prx_in_sandbox(title_id);
    apply_native_xml_patches_if_needed(title_id);
    apply_qssr_gfx_trim_if_needed(title_id);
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
                                   int fw_dec, int skip_hen,
                                   char *bad_crit_out, size_t bad_crit_len,
                                   int *out_missing_opt, int *out_has_leonida,
                                   int *out_has_vicefx) {
    if (bad_crit_out && bad_crit_len > 0) bad_crit_out[0] = '\0';
    if (out_missing_opt) *out_missing_opt = 0;
    if (out_has_leonida) *out_has_leonida = 0;
    if (out_has_vicefx) *out_has_vicefx = 0;

    FILE *pf = fopen(profile_path, "r");
    if (!pf)
        return -1;

    char line[256];
    char elf_path[448];
    char elf_name[128];
    while (fgets(line, sizeof(line), pf) != NULL) {
        trim_line(line);
        if (!line[0] || line[0] == '!')
            continue;
        if (is_leonida_directive(line)) {
            if (out_has_leonida) *out_has_leonida = 1;
            if (!resolve_leonida_elf(configured_leonida, elf_path, sizeof(elf_path),
                                     elf_name, sizeof(elf_name))) {
                run_log_fast("preflight warn missing=@leonida");
                if (out_missing_opt) (*out_missing_opt)++;
            }
            continue;
        }
        char cond_elf[128];
        int cond_match = 0;
        const char *check_name = line;
        if (parse_if_fw_directive(line, fw_dec, &cond_match, cond_elf, sizeof(cond_elf))) {
            if (!cond_match || !cond_elf[0])
                continue;
            check_name = cond_elf;
        } else if (line[0] == '#') {
            continue;
        }
        if (!is_safe_filename(check_name))
            continue;
        if (is_leonida_loader_name(check_name) && out_has_leonida)
            *out_has_leonida = 1;
        if (is_vicefx_name(check_name) && out_has_vicefx)
            *out_has_vicefx = 1;
        if (skip_hen && is_hen_elf(check_name)) {
            run_log_fast("preflight skip_hen=%s", check_name);
            continue;
        }

        int from_pldmgr = 0;
        int ok = resolve_payload_path(check_name, elf_path, sizeof(elf_path),
                                      elf_name, sizeof(elf_name), &from_pldmgr);
        if (!ok) {
            if (is_critical_elf(check_name) && !(skip_hen && is_hen_elf(check_name))) {
                run_log("preflight abort critical=%s", check_name);
                if (bad_crit_out && bad_crit_len > 0) {
                    snprintf(bad_crit_out, bad_crit_len, "%.*s",
                             (int)(bad_crit_len - 1), check_name);
                }
                fclose(pf);
                return -2;
            }
            run_log_fast("preflight warn optional=%s", check_name);
            if (out_missing_opt) (*out_missing_opt)++;
        } else if (from_pldmgr) {
            run_log_fast("preflight fallback pldmgr %s -> %s", check_name, elf_path);
        }
    }

    fclose(pf);
    run_log("preflight ok missing_opt=%d", out_missing_opt ? *out_missing_opt : 0);
    return 0;
}

static int read_vfx_pid_file(pid_t *out_pid, time_t *out_start_sec, time_t *out_mtime) {
    if (out_pid) *out_pid = -1;
    if (out_start_sec) *out_start_sec = 0;
    if (out_mtime) *out_mtime = 0;
    struct stat st;
    if (stat("/data/viceFx/ps5-fg-auto.pid", &st) != 0)
        return 0;
    if (out_mtime) *out_mtime = st.st_mtime;
    FILE *f = fopen("/data/viceFx/ps5-fg-auto.pid", "rb");
    if (!f)
        return 0;
    char buf[96] = {0};
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    long pid_val = 0;
    unsigned long long ts_us = 0;
    int parsed = sscanf(buf, "%ld %llu", &pid_val, &ts_us);
    if (parsed >= 1 && pid_val > 0) {
        if (out_pid) *out_pid = (pid_t)pid_val;
        if (out_start_sec && parsed >= 2 && ts_us > 1000000ULL)
            *out_start_sec = (time_t)(ts_us / 1000000ULL);
        return 1;
    }
    return 0;
}

int main(void) {
    char default_profile[128];
    char launch_title[64];
    char leonida_elf[128];
    int launch_delay_sec = 0;
    int fan_target_c = VMCH_FAN_DEFAULT_C;
    int skip_hen = 0;
    int fw_dec = get_fw_decimal();
    load_config(default_profile, sizeof(default_profile),
                launch_title, sizeof(launch_title),
                leonida_elf, sizeof(leonida_elf),
                &launch_delay_sec, &fan_target_c, &skip_hen);

    char slot_val[VMCH_SLOT_LEN];
    read_slot_value(slot_val, sizeof(slot_val));
    int is_action = (strncmp(slot_val, "ACTION:", 7) == 0);
    if (is_action) {
        run_log_open_path(VMCH_ACTION_LOG_PATH);
        run_log("start version=%s fw=%d.%02d slot=%s default=%s title=%s leonida=%s delay=%ds fan=%dC skip_hen=%d",
                VMCH_VERSION, fw_dec / 100, fw_dec % 100,
                slot_val, default_profile, launch_title, leonida_elf,
                launch_delay_sec, fan_target_c, skip_hen);
    }

    /* Fast path: on-demand warm-boot actions skip warm-session probe. */
    if (strcmp(slot_val, "ACTION:LEONIDA") == 0) {
        char leo_path[448];
        char resolved[128];
        if (!resolve_leonida_elf(leonida_elf, leo_path, sizeof(leo_path),
                                 resolved, sizeof(resolved))) {
            run_log("action=LEONIDA missing in %s/payloads/ and %s",
                    VMCH_DATA_DIR, VMCH_PLDMGR_PAYLOADS_DIR);
            vmch_notify_err("Vice Machine: LeonidaLoader*.elf no encontrado");
            run_log_close();
            return 1;
        }
        /* Guard against 0x8f6b000 / FSR4-compile collision right after ACTION:RESTART_GAME:
         * verify ViceFX is actually alive via live process name (never raw kill(pid,0)
         * on a stale PID file, which false-positives when leonida-ee reuses that PID). */
        int vfx_alive = is_process_running("vicefx") || is_process_running("mvfg");
        if (sceSystemServiceGetAppIdOfRunningBigApp() > 0 && vfx_alive) {
            pid_t vfx_pid = -1;
            time_t vfx_start_sec = 0;
            time_t vfx_pid_mtime = 0;
            (void)read_vfx_pid_file(&vfx_pid, &vfx_start_sec, &vfx_pid_mtime);
            time_t vfx_mtime = 0;
            char st_buf[256];
            int have_st = read_vfx_status_snap(&vfx_mtime, st_buf, sizeof(st_buf));
            time_t session_floor = (vfx_start_sec > 0) ? vfx_start_sec : vfx_pid_mtime;
            time_t now_s = time(NULL);
            int base_val = 0;
            char ups[24];
            parse_vfx_status_kv(st_buf, &base_val, ups, sizeof(ups));
            int want_fsr4 = dir_exists_path("/data/viceFx/ps5-fg-upscaler-fsr4") ||
                            dir_exists_path("/data/viceFx/ps5-fg-upscaler-fsr4full");
            int fsr4_ok = (!want_fsr4 || strncmp(ups, "fsr4", 4) == 0);
            int fresh_for_session = (session_floor > 0 && vfx_mtime > 0)
                                        ? (vfx_mtime >= session_floor)
                                        : (vfx_mtime > 0 && (now_s <= 0 || (now_s - vfx_mtime) <= 120));
            int status_live = have_st && has_vfx_v1_token(st_buf) &&
                              (base_val > 0) && fsr4_ok && fresh_for_session;
            if (!status_live) {
                snapshot_vfx_status();
                run_log("action=LEONIDA waiting for ViceFX 3D+FSR4 (have_st=%d base=%d ups=%s pid=%d age=%llds floor=%lld)",
                        have_st, base_val, ups, (int)vfx_pid,
                        (long long)(now_s - vfx_mtime), (long long)session_floor);
                vmch_notify("Vice Machine: esperando ViceFX FSR4 antes de Leonida...");
                if (wait_for_vicefx_ready(45, 1) != 0) {
                    run_log("action=LEONIDA abort: ViceFX not ready after 45s");
                    vmch_notify_err("Vice Machine: ViceFX no listo; Leonida cancelado por seguridad");
                    run_log_close();
                    return 1;
                }
            }
        }
        /* Ensure ps5debug-NG (:744) is running so Leonida code toggles work even
         * if a prior post-launch step was skipped. */
        if (!tcp_port_open(VMCH_PS5DEBUG_PORT)) {
            char dbg_path[448];
            char dbg_name[128];
            int dbg_from_pldmgr = 0;
            if (resolve_payload_path("ps5debug-NG.elf", dbg_path, sizeof(dbg_path),
                                     dbg_name, sizeof(dbg_name), &dbg_from_pldmgr)) {
                size_t dbg_sent = 0;
                int dbg_err = 0;
                int dbg_rc = send_elf_file(dbg_path, 2, &dbg_sent, &dbg_err);
                run_log("action=LEONIDA auto-ps5debug elf=%s pldmgr=%d rc=%d bytes=%zu errno=%d",
                        dbg_name, dbg_from_pldmgr, dbg_rc, dbg_sent, dbg_err);
                if (dbg_rc == 0) {
                    usleep(1000000);
                } else {
                    vmch_notify_err("Vice Machine: aviso, fallo ps5debug-NG (rc=%d)", dbg_rc);
                }
            }
        }
        size_t sent = 0;
        int err = 0;
        int rc = send_elf_file(leo_path, 2, &sent, &err);
        run_log("action=LEONIDA elf=%s path=%s rc=%d bytes=%zu errno=%d",
                resolved, leo_path, rc, sent, err);
        if (rc == 0) {
            vmch_notify("Vice Machine: %s lanzado", resolved);
            dismiss_webkit_to_home();
            run_log_close();
            return 0;
        }
        vmch_notify_err("Vice Machine: error lanzando %s (rc=%d)", resolved, rc);
        run_log_close();
        return 1;
    }

    if (strcmp(slot_val, "ACTION:LAUNCH_GAME") == 0) {
        dismiss_webkit_to_home();
        launch_title_uri(launch_title);
        run_log_close();
        return 0;
    }

    if (strcmp(slot_val, "ACTION:PLDMGR") == 0) {
        char pm_path[448];
        char pm_name[128];
        int pm_from_pldmgr = 0;
        if (!resolve_payload_path("pldmgr.elf", pm_path, sizeof(pm_path),
                                  pm_name, sizeof(pm_name), &pm_from_pldmgr)) {
            run_log("action=PLDMGR missing pldmgr.elf");
            vmch_notify_err("Vice Machine: pldmgr.elf no encontrado");
            run_log_close();
            return 1;
        }
        size_t sent = 0;
        int err = 0;
        int rc = send_elf_file(pm_path, 2, &sent, &err);
        run_log("action=PLDMGR elf=%s pldmgr=%d rc=%d bytes=%zu errno=%d",
                pm_name, pm_from_pldmgr, rc, sent, err);
        if (rc == 0) {
            vmch_notify("Vice Machine: pldmgr activo (:8084)");
            dismiss_webkit_to_home();
            run_log_close();
            return 0;
        }
        vmch_notify_err("Vice Machine: error lanzando pldmgr (rc=%d)", rc);
        run_log_close();
        return 1;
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
            int exited = 0;
            uint64_t deadline = mono_ms() + 6000ULL;
            while (mono_ms() < deadline) {
                if (sceSystemServiceGetAppIdOfRunningBigApp() <= 0) {
                    exited = 1;
                    break;
                }
                usleep(100000);
            }
            if (!exited) {
                run_log("restart_game abort: app_id=0x%08x still running after 6000ms",
                        (uint32_t)running_id);
                vmch_notify_err("Vice Machine: %s no se cerro a tiempo; reinicio cancelado", launch_title);
                run_log_close();
                return 1;
            }
            usleep(500000);
        }
        launch_title_uri(launch_title);
        run_log_close();
        return 0;
    }

    /* Native RAM-only Anti-Double-kstuff Guard (preserve cold-boot last_run.log on warm runs) */
    char warm_reason[48] = {0};
    int warm = is_warm_session(warm_reason, sizeof(warm_reason));
    run_log_open_path(warm ? VMCH_ACTION_LOG_PATH : VMCH_LOG_PATH);
    run_log("start version=%s fw=%d.%02d slot=%s default=%s title=%s leonida=%s delay=%ds fan=%dC skip_hen=%d",
            VMCH_VERSION, fw_dec / 100, fw_dec % 100,
            slot_val, default_profile, launch_title, leonida_elf,
            launch_delay_sec, fan_target_c, skip_hen);
    run_log("session=%s", warm_reason);
    if (warm) {
        vmch_notify_err("Vice Machine: sesion activa (%s) — kstuff/OnionHEN bloqueados", warm_reason);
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
        vmch_notify_err("Vice Machine: perfil no encontrado\n%s", profile_path);
        dismiss_webkit_to_home();
        run_log_close();
        return 1;
    }
    fclose(pf);

    /* Pre-flight validation before running any ELF in the chain */
    char bad_crit[256] = {0};
    int missing_opt = 0;
    int has_leonida = 0;
    int has_vicefx = 0;
    if (preflight_check_profile(profile_path, leonida_elf, fw_dec, skip_hen,
                                bad_crit, sizeof(bad_crit), &missing_opt,
                                &has_leonida, &has_vicefx) != 0) {
        vmch_notify_err("Vice Machine: falta/corrupto %s\nRevisa %s/payloads/", bad_crit, VMCH_DATA_DIR);
        dismiss_webkit_to_home();
        run_log_close();
        return 1;
    }

    if (fan_target_c >= VMCH_FAN_MIN_C && fan_target_c <= VMCH_FAN_MAX_C) {
        int prev_c = -1, ver_c = -1;
        int frc = apply_fan_target_once(fan_target_c, &prev_c, &ver_c);
        run_log("fan_target init target=%dC prev=%dC verified=%dC rc=%d has_vicefx=%d",
                fan_target_c, prev_c, ver_c, frc, has_vicefx);
        if (has_vicefx) {
            sync_vicefx_fan_flag(fan_target_c);
        }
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
    int pldmgr_sent = 0;
    int ps5debug_sent = 0;
    int aborted = 0;
    int last_step_skipped = 0;
    int fan_watchdog_started = 0;
    while (fgets(line, sizeof(line), pf) != NULL) {
        trim_line(line);
        if (!line[0])
            continue;

        char elf_path[448] = {0};
        char resolved_elf[128] = {0};
        char cond_elf[128] = {0};
        const char *req_name = line;
        const char *target_elf = line;
        int from_pldmgr = 0;
        int cond_match = 0;
        if (is_leonida_directive(line)) {
            if (!resolve_leonida_elf(leonida_elf, elf_path, sizeof(elf_path),
                                     resolved_elf, sizeof(resolved_elf))) {
                run_log_fast("skip optional missing @leonida");
                skip_count++;
                last_step_skipped = 1;
                continue;
            }
            /* Legacy LeonidaLoader*.elf uses ps5debug-NG (:744); GoodLoader attaches natively. */
            if (!str_istarts_with(resolved_elf, "goodloader") && !tcp_port_open(VMCH_PS5DEBUG_PORT)) {
                char dbg_path[448];
                char dbg_name[128];
                int dbg_from_pldmgr = 0;
                if (resolve_payload_path("ps5debug-NG.elf", dbg_path, sizeof(dbg_path),
                                         dbg_name, sizeof(dbg_name), &dbg_from_pldmgr)) {
                    size_t dbg_sent = 0;
                    int dbg_err = 0;
                    int dbg_rc = send_elf_file(dbg_path, 2, &dbg_sent, &dbg_err);
                    run_log("directive @leonida auto-ps5debug elf=%s pldmgr=%d rc=%d bytes=%zu errno=%d",
                            dbg_name, dbg_from_pldmgr, dbg_rc, dbg_sent, dbg_err);
                    if (dbg_rc == 0)
                        usleep(1000000);
                }
            }
            req_name = resolved_elf;
            target_elf = resolved_elf;
        } else if (parse_if_fw_directive(line, fw_dec, &cond_match, cond_elf, sizeof(cond_elf))) {
            if (!cond_match || !cond_elf[0]) {
                /* Do NOT set last_step_skipped here: an unmatched @if-fw entry
                 * must never cancel a sacred !5000/!7000 delay from the prior step. */
                continue;
            }
            req_name = cond_elf;
            if (skip_hen && is_hen_elf(req_name)) {
                run_log_fast("skip_hen %s", req_name);
                skip_count++;
                last_step_skipped = 1;
                continue;
            }
            if (!resolve_payload_path(req_name, elf_path, sizeof(elf_path),
                                      resolved_elf, sizeof(resolved_elf), &from_pldmgr)) {
                if (is_critical_elf(req_name)) {
                    run_log("abort chain: critical missing %s", req_name);
                    vmch_notify_err("Vice Machine: falta %s", req_name);
                    aborted = 1;
                    break;
                }
                run_log_fast("skip optional invalid/missing %s", req_name);
                skip_count++;
                last_step_skipped = 1;
                continue;
            }
            if (from_pldmgr) {
                run_log_fast("fallback pldmgr %s -> %s", req_name, elf_path);
            }
            target_elf = resolved_elf[0] ? resolved_elf : req_name;
        } else if (line[0] == '#') {
            int was_launched = launched_early;
            handle_profile_directive(line, &no_auto_launch, &launched_early,
                                     &post_aborted, launch_title, sizeof(launch_title),
                                     has_leonida);
            if (launched_early && !was_launched &&
                fan_target_c >= VMCH_FAN_MIN_C && fan_target_c <= VMCH_FAN_MAX_C) {
                int prev_c = -1, ver_c = -1;
                int frc = apply_fan_target_once(fan_target_c, &prev_c, &ver_c);
                run_log("fan_target launch target=%dC prev=%dC verified=%dC rc=%d (no-fork)",
                        fan_target_c, prev_c, ver_c, frc);
            }
            if (post_aborted)
                break;
            continue;
        } else if (line[0] == '!') {
            int ms = atoi(line + 1);
            if (last_step_skipped) {
                run_log_fast("skip delay %dms (prev step skipped)", ms);
                last_step_skipped = 0;
                continue;
            }
            if (ms > 0 && ms <= 60000) {
                run_log_fast("delay %dms", ms);
                usleep((useconds_t)ms * 1000u);
            }
            continue;
        } else if (!is_safe_filename(line)) {
            continue;
        } else {
            if (skip_hen && is_hen_elf(line)) {
                run_log_fast("skip_hen %s", line);
                skip_count++;
                last_step_skipped = 1;
                continue;
            }
            if (!resolve_payload_path(line, elf_path, sizeof(elf_path),
                                      resolved_elf, sizeof(resolved_elf), &from_pldmgr)) {
                if (is_critical_elf(line)) {
                    run_log("abort chain: critical missing %s", line);
                    vmch_notify_err("Vice Machine: falta %s", line);
                    aborted = 1;
                    break;
                }
                run_log_fast("skip optional invalid/missing %s", line);
                skip_count++;
                last_step_skipped = 1;
                continue;
            }
            if (from_pldmgr) {
                run_log_fast("fallback pldmgr %s -> %s", line, elf_path);
            }
            target_elf = resolved_elf[0] ? resolved_elf : line;
        }

        last_step_skipped = 0;

        /* Prevent duplicate kstuff*.elf inside a single profile without blocking
         * subsequent daemons (OnionHEN.elf, ps5debug-NG.elf, pldmgr.elf). */
        int is_kstuff = is_kstuff_name(target_elf);
        if (kstuff_sent && is_kstuff) {
            run_log("skip duplicate %s", target_elf);
            continue;
        }

        int is_crit = is_critical_elf(req_name) || is_critical_elf(target_elf);
        int is_onion = is_hen_elf(req_name) || is_hen_elf(target_elf);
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
            if (str_istarts_with(target_elf, "pldmgr")) {
                pldmgr_sent = 1;
            }
            if (str_istarts_with(target_elf, "ps5debug")) {
                ps5debug_sent = 1;
            }
        } else {
            fail_count++;
            if (is_kstuff) {
                run_log("abort chain: %s failed (rc=%d)", target_elf, rc);
                vmch_notify_err("Vice Machine: fallo %s (rc=%d) — cadena detenida", target_elf, rc);
                aborted = 1;
                break;
            }
            if (is_onion) {
                vmch_notify_err("Vice Machine: fallo OnionHEN.elf (rc=%d, err=%d)", rc, send_errno);
            }
        }
    }
    fclose(pf);

    run_log("summary ok=%d fail=%d skip=%d aborted=%d post_aborted=%d no_auto_launch=%d dev_mode=%d",
            ok_count, fail_count, skip_count, aborted, post_aborted, no_auto_launch, g_dev_mode);

    if (!aborted) {
        /* Optional dev_mode (config.json): auto-load klogsrv.elf (:3232) & pldmgr.elf (:8084)
         * before game launch so clean production profiles (dev_mode=false) stay zero-bloat. */
        if (g_dev_mode && !tcp_port_open(VMCH_KLOG_PORT) && !is_process_running("klogsrv")) {
            char kl_path[448], kl_name[128];
            int kl_fb = 0;
            if (resolve_payload_path("klogsrv.elf", kl_path, sizeof(kl_path),
                                     kl_name, sizeof(kl_name), &kl_fb)) {
                size_t sent_b = 0;
                int s_err = 0;
                int krc = send_elf_file(kl_path, 2, &sent_b, &s_err);
                run_log("dev_mode auto-klogsrv elf=%s rc=%d bytes=%zu errno=%d",
                        kl_name, krc, sent_b, s_err);
                if (krc == 0) {
                    ok_count++;
                    usleep(300000);
                }
            }
        }
        if (g_dev_mode && !pldmgr_sent && !is_process_running("pldmgr")) {
            char pm_path[448], pm_name[128];
            int pm_fb = 0;
            if (resolve_payload_path("pldmgr.elf", pm_path, sizeof(pm_path),
                                     pm_name, sizeof(pm_name), &pm_fb)) {
                size_t sent_b = 0;
                int s_err = 0;
                int prc = send_elf_file(pm_path, 2, &sent_b, &s_err);
                run_log("dev_mode auto-pldmgr elf=%s rc=%d bytes=%zu errno=%d",
                        pm_name, prc, sent_b, s_err);
                if (prc == 0) {
                    pldmgr_sent = 1;
                    ok_count++;
                    usleep(500000);
                }
            }
        }

        if (fail_count == 0 && !post_aborted) {
            if (launched_early) {
                vmch_notify("Vice Machine listo (%d payloads)\n%s",
                            ok_count,
                            has_vicefx ? "ViceFX + servicios activos" : "QSSR + servicios activos");
            } else if (!no_auto_launch && launch_title[0]) {
                vmch_notify("Vice Machine listo (%d payloads)\nAbriendo %s...", ok_count, launch_title);
            } else {
                vmch_notify("Vice Machine listo (%d payloads)\nOrbis OS operativo", ok_count);
            }
        } else if (fail_count > 0) {
            vmch_notify_err("Vice Machine: %d OK, %d omitidos/error (ver last_run.log)", ok_count, fail_count);
        }

        if (!fan_watchdog_started) {
            int manage_fan = (fan_target_c >= VMCH_FAN_MIN_C && fan_target_c <= VMCH_FAN_MAX_C &&
                              !has_vicefx);
            if (manage_fan) {
                int prev_c = -1, ver_c = -1;
                int frc = apply_fan_target_once(fan_target_c, &prev_c, &ver_c);
                run_log("fan_target pre-launch target=%dC prev=%dC verified=%dC rc=%d watchdog=1",
                        fan_target_c, prev_c, ver_c, frc);
            } else {
                run_log("shutdown_supervisor start manage_fan=0 has_vicefx=%d", has_vicefx);
            }
            start_fan_watchdog(fan_target_c, manage_fan);
            fan_watchdog_started = 1;
        }

        if (!launched_early && !no_auto_launch && launch_title[0]) {
            if (g_dev_mode && has_vicefx && !ps5debug_sent)
                snapshot_vfx_status();
            if (launch_delay_sec > 0)
                sleep((unsigned int)launch_delay_sec);
            launch_title_uri(launch_title);
        }

        /* Optional dev_mode: auto-load ps5debug-NG.elf AFTER ViceFX settles (if active)
         * so dev tools never collide with ViceFX on 0x8f6b000. */
        if (g_dev_mode && !post_aborted && !ps5debug_sent && !tcp_port_open(VMCH_PS5DEBUG_PORT)) {
            int can_dbg = 1;
            if (has_vicefx && !launched_early && !no_auto_launch) {
                can_dbg = (wait_for_vicefx_ready(60, 0) == 0);
            }
            if (can_dbg) {
                char dbg_path[448], dbg_name[128];
                int dbg_fb = 0;
                if (resolve_payload_path("ps5debug-NG.elf", dbg_path, sizeof(dbg_path),
                                         dbg_name, sizeof(dbg_name), &dbg_fb)) {
                    size_t sent_b = 0;
                    int s_err = 0;
                    int drc = send_elf_file(dbg_path, 2, &sent_b, &s_err);
                    run_log("dev_mode auto-ps5debug elf=%s rc=%d bytes=%zu errno=%d",
                            dbg_name, drc, sent_b, s_err);
                }
            }
        }

        if (fan_target_c >= VMCH_FAN_MIN_C && fan_target_c <= VMCH_FAN_MAX_C) {
            int prev_c = -1, ver_c = -1;
            int frc = apply_fan_target_once(fan_target_c, &prev_c, &ver_c);
            run_log("fan_target post target=%dC prev=%dC verified=%dC rc=%d watchdog=%d",
                    fan_target_c, prev_c, ver_c, frc, fan_watchdog_started);
        }
    }

    run_log_close();
    return (fail_count == 0 && !aborted && !post_aborted) ? 0 : 1;
}
