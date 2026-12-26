/*
 * Vice Machine WebKit Installer (VMCH00001) — Main Entry Point
 * Author: @ThePajaXD (MIT License)
 *
 * Starts a local HTTP server on port 18184, opens the browser to populate
 * the isolated offline AppCache, registers the Vice Machine homescreen tile
 * (VMCH00001), and exits cleanly.
 */

#include <microhttpd.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include "vicemachine.h"
#include "http_server.h"
#include "ps5_launcher.h"

static pid_t find_pid(const char *name) {
    int mib[4] = {1, 14, 8, 0};
    pid_t mypid = getpid();
    pid_t pid = -1;
    size_t buf_size = 0;
    uint8_t *buf;

    if (sysctl(mib, 4, 0, &buf_size, 0, 0) || buf_size == 0) {
        installer_log("[VMCH] sysctl size query failed\n");
        return -1;
    }

    /* Leave 25% headroom in case processes spawn between size query and read. */
    buf_size += buf_size / 4;
    if (!(buf = malloc(buf_size))) {
        installer_log("[VMCH] malloc failed\n");
        return -1;
    }

    if (sysctl(mib, 4, buf, &buf_size, 0, 0)) {
        installer_log("[VMCH] sysctl read failed\n");
        free(buf);
        return -1;
    }

    /* KERN_PROC_ALL scan matching FreeBSD 12 / Orbis kinfo_proc layout
     * (ki_pid @ 72, ki_tdname @ 447). */
    const uint8_t *end = buf + buf_size;
    for (const uint8_t *ptr = buf; ptr + 4 <= end;) {
        int ki_structsize = *(const int *)ptr;
        if (ki_structsize < 467 || ptr + ki_structsize > end)
            break;
        pid_t ki_pid = *(const pid_t *)(ptr + 72);
        char tdname[24];
        memcpy(tdname, ptr + 447, 19);
        tdname[19] = '\0';

        ptr += ki_structsize;
        if (!strcmp(name, tdname) && ki_pid != mypid) {
            pid = ki_pid;
        }
    }

    free(buf);
    return pid;
}

extern int sceNetCtlInit(void);
extern int sceUserServiceInitialize(void *);
extern int sceUserServiceGetForegroundUser(int *);
extern int sceLncUtilInitialize(void);
extern int sceLncUtilTerminate(void);
extern int32_t sceLncUtilGetAppId(const char *title_id);
extern int32_t sceLncUtilKillApp(int32_t app_id);

__attribute__((used)) volatile const char vmch_version_sig[] =
    "VMCH_VER:" VMCH_FULL_VERSION;

int main(void) {
    struct MHD_Daemon *daemon;
    pid_t pid;

    syscall(SYS_thr_set_name, -1, VMCH_THREAD_NAME);

    /* Stop any previous Vice Machine installer instance only (never touches
     * WKAL00001, LITE00001, PMCH00001, or other background services). */
    while ((pid = find_pid(VMCH_THREAD_NAME)) > 0) {
        if (kill(pid, SIGKILL)) {
            installer_log("[VMCH] kill failed\n");
            return EXIT_FAILURE;
        }
        sleep(1);
    }

    installer_log("[VMCH] Vice Machine WebKit Installer v%s (built %s) on port %d...\n",
                  VMCH_FULL_VERSION, VMCH_BUILD_TIME, VMCH_PORT);

    int err;
    if ((err = sceNetCtlInit()) == 0) {
        installer_log("[VMCH] Network Controller initialized.\n");
    } else {
        installer_log("[VMCH] sceNetCtlInit failed: 0x%08X\n", err);
    }

    int user_prio = 256;
    if ((err = sceUserServiceInitialize(&user_prio)) == 0) {
        installer_log("[VMCH] User Service initialized.\n");
    } else {
        installer_log("[VMCH] sceUserServiceInitialize failed: 0x%08X\n", err);
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    signal(SIGTERM, SIG_IGN);

    daemon = MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_DEBUG,
                              VMCH_PORT, NULL, NULL, &http_on_request,
                              NULL,
                              MHD_OPTION_THREAD_POOL_SIZE, (unsigned int)8,
                              MHD_OPTION_END);

    if (NULL == daemon) {
        installer_log("[VMCH] Failed to start HTTP daemon on port %d!\n", VMCH_PORT);
        installer_notify("Vice Machine Installer: Error\nHTTP server failed on :18184");
        return 1;
    }

    installer_log("[VMCH] Server listening on 127.0.0.1:%d. Launching browser...\n", VMCH_PORT);

    int uid = -1;
    char uid_param[32] = "";
    if (sceUserServiceGetForegroundUser(&uid) == 0 && uid > 0) {
        snprintf(uid_param, sizeof(uid_param), "&uid=%08x", (unsigned int)uid);
    }

    char browser_url[256];
    snprintf(browser_url, sizeof(browser_url),
             "http://127.0.0.1:%d/?v=%s%s", VMCH_PORT, VMCH_FULL_VERSION, uid_param);
    ps5_launch_browser(browser_url);

    int webkit_clear_attempts = 0;

    while (atomic_load(&http_keep_running)) {
        if (atomic_load(&webkit_data_cleared)) {
            atomic_store(&webkit_data_cleared, 0);
            webkit_clear_attempts++;

            if (webkit_clear_attempts <= 1) {
                usleep(500000);
                installer_log("[VMCH] Re-launching browser after WebKit data clear...\n");
                char retry_url[256];
                snprintf(retry_url, sizeof(retry_url),
                         "http://127.0.0.1:%d/?v=%s%s&retry=1",
                         VMCH_PORT, VMCH_FULL_VERSION, uid_param);
                ps5_launch_browser(retry_url);
            } else {
                installer_log("[VMCH] WebKit clear already attempted, not re-launching.\n");
            }
        }
        usleep(100000);
    }

    if (atomic_load(&install_completed)) {
        installer_notify("Vice Machine v%s (VMCH00001)\nInstalled & cached on :18184!", VMCH_FULL_VERSION);
    }
    installer_log_wakeup();

    usleep(900000);

    if (daemon)
        MHD_stop_daemon(daemon);

    if (atomic_load(&install_completed)) {
        sceLncUtilInitialize();
        int32_t app_id = sceLncUtilGetAppId(VMCH_TITLE_ID);
        if (app_id > 0) {
            sceLncUtilKillApp(app_id);
        }
        sceLncUtilTerminate();
    }

    sleep(1);

    return 0;
}
