#pragma once
/*
 * Shared FreeBSD 12 / Orbis KERN_PROC_ALL process lookup helpers for
 * Vice Machine (VMCH00001). Keeps kinfo_proc offsets (ki_pid @ 72,
 * ki_tdname @ 447) in a single place across installer & vice_runner.
 */

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

static inline int vmch_str_icontains(const char *haystack, const char *needle) {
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

/* Allocate and fetch KERN_PROC_ALL with ENOMEM retry so process churn never
 * causes a false negative in Anti-Double-kstuff detection. Caller frees buffer. */
static inline uint8_t *vmch_sysctl_proc_all(size_t *out_size) {
    int mib[4] = {1, 14, 8, 0};
    size_t buf_size = 0;
    if (out_size) *out_size = 0;
    if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) != 0 || buf_size == 0)
        return NULL;

    buf_size += buf_size / 2 + 4096;
    for (int attempt = 0; attempt < 3; attempt++) {
        uint8_t *buf = (uint8_t *)malloc(buf_size);
        if (!buf)
            return NULL;
        size_t got = buf_size;
        if (sysctl(mib, 4, buf, &got, NULL, 0) == 0) {
            if (out_size) *out_size = got;
            return buf;
        }
        int err = errno;
        free(buf);
        if (err != ENOMEM)
            return NULL;
        buf_size += buf_size / 2 + 8192;
    }
    return NULL;
}

static inline pid_t vmch_proc_find_exact(const char *name) {
    if (!name || !name[0])
        return -1;
    pid_t mypid = getpid();
    pid_t pid = -1;
    size_t buf_size = 0;
    uint8_t *buf = vmch_sysctl_proc_all(&buf_size);
    if (!buf)
        return -1;

    const uint8_t *end = buf + buf_size;
    for (const uint8_t *ptr = buf; ptr + 4 <= end;) {
        int ki_structsize = 0;
        memcpy(&ki_structsize, ptr, sizeof(ki_structsize));
        if (ki_structsize < 467 || ptr + ki_structsize > end)
            break;
        pid_t ki_pid = 0;
        memcpy(&ki_pid, ptr + 72, sizeof(ki_pid));
        char tdname[24];
        memcpy(tdname, ptr + 447, 19);
        tdname[19] = '\0';
        ptr += ki_structsize;

        if (ki_pid != mypid && strcmp(name, tdname) == 0) {
            pid = ki_pid;
        }
    }

    free(buf);
    return pid;
}

static inline int vmch_proc_find_any_substr(const char *const *needles, size_t count,
                                            char *matched_out, size_t matched_len) {
    if (!needles || count == 0)
        return 0;
    pid_t mypid = getpid();
    size_t buf_size = 0;
    uint8_t *buf = vmch_sysctl_proc_all(&buf_size);
    if (!buf)
        return 0;

    int found = 0;
    const uint8_t *end = buf + buf_size;
    for (const uint8_t *ptr = buf; ptr + 4 <= end && !found;) {
        int ki_structsize = 0;
        memcpy(&ki_structsize, ptr, sizeof(ki_structsize));
        if (ki_structsize < 467 || ptr + ki_structsize > end)
            break;
        pid_t ki_pid = 0;
        memcpy(&ki_pid, ptr + 72, sizeof(ki_pid));
        char tdname[24];
        memcpy(tdname, ptr + 447, 19);
        tdname[19] = '\0';
        ptr += ki_structsize;

        if (ki_pid == mypid)
            continue;
        for (size_t i = 0; i < count; i++) {
            if (vmch_str_icontains(tdname, needles[i])) {
                if (matched_out && matched_len > 0) {
                    snprintf(matched_out, matched_len, "%.*s",
                             (int)(matched_len - 1), tdname);
                }
                found = 1;
                break;
            }
        }
    }

    free(buf);
    return found;
}

/* Collect unique PIDs (> 1, != self) whose ki_tdname matches any substring in
 * needles (case-insensitive) and does not match any substring in excludes. */
static inline size_t vmch_proc_collect_matching(const char *const *needles, size_t needle_count,
                                                const char *const *excludes, size_t exclude_count,
                                                pid_t *out_pids, size_t max_pids) {
    if (!needles || needle_count == 0 || !out_pids || max_pids == 0)
        return 0;
    pid_t mypid = getpid();
    size_t buf_size = 0;
    uint8_t *buf = vmch_sysctl_proc_all(&buf_size);
    if (!buf)
        return 0;

    size_t found = 0;
    const uint8_t *end = buf + buf_size;
    for (const uint8_t *ptr = buf; ptr + 4 <= end && found < max_pids;) {
        int ki_structsize = 0;
        memcpy(&ki_structsize, ptr, sizeof(ki_structsize));
        if (ki_structsize < 467 || ptr + ki_structsize > end)
            break;
        pid_t ki_pid = 0;
        memcpy(&ki_pid, ptr + 72, sizeof(ki_pid));
        char tdname[24];
        memcpy(tdname, ptr + 447, 19);
        tdname[19] = '\0';
        ptr += ki_structsize;

        if (ki_pid <= 1 || ki_pid == mypid)
            continue;
        int excluded = 0;
        for (size_t e = 0; excludes && e < exclude_count; e++) {
            if (vmch_str_icontains(tdname, excludes[e])) {
                excluded = 1;
                break;
            }
        }
        if (excluded)
            continue;
        int matched = 0;
        for (size_t i = 0; i < needle_count; i++) {
            if (vmch_str_icontains(tdname, needles[i])) {
                matched = 1;
                break;
            }
        }
        if (!matched)
            continue;
        int dup = 0;
        for (size_t k = 0; k < found; k++) {
            if (out_pids[k] == ki_pid) {
                dup = 1;
                break;
            }
        }
        if (!dup)
            out_pids[found++] = ki_pid;
    }

    free(buf);
    return found;
}
