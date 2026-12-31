/*
 * Vice Machine — On-Console Missing-Payload HTTPS Fetcher (libSceHttp2)
 * Author: @ThePajaXD (MIT License)
 *
 * Clean-room zero-PC companion for ViceMachine_WebKit.elf:
 * - Checks /data/vice_machine/payloads/ and /data/pldmgr/payloads/ first
 * - Downloads ONLY missing payloads from official GitHub Release URLs
 *   (configurable via /data/vice_machine/payload_sources.json)
 * - Streams in 32 KiB chunks to a .part file, validates ELF64 magic, and
 *   atomically renames into place
 * - Aborts cleanly when offline so offline installs never stall or fail
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "vicemachine.h"
#include "payload_fetcher.h"

extern int sceNetInit(void);
extern int sceNetPoolCreate(const char *, int, int);
extern int sceNetPoolDestroy(int);
extern int sceSslInit(size_t);
extern int sceSslTerm(int);
extern int sceHttp2Init(int, int, size_t, int);
extern int sceHttp2Term(int);
extern int sceHttp2CreateTemplate(int, const char *, int, int);
extern int sceHttp2DeleteTemplate(int);
extern int sceHttp2SetAutoRedirect(int, int);
extern int sceHttp2SetConnectTimeOut(int, uint32_t);
extern int sceHttp2SetRecvTimeOut(int, uint32_t);
extern int sceHttp2SslDisableOption(int, uint32_t);
extern int sceHttp2CreateRequestWithURL(int, const char *, const char *, uint64_t);
extern int sceHttp2DeleteRequest(int);
extern int sceHttp2SendRequest(int, const void *, size_t);
extern int sceHttp2GetStatusCode(int, int *);
extern int sceHttp2ReadData(int, void *, size_t);

#define VMCH_PLDMGR_PAYLOADS_DIR "/data/pldmgr/payloads"
#define VMCH_FETCH_CHUNK 32768
#define VMCH_FETCH_MIN_ELF 4096
#define VMCH_FETCH_MAX_ELF (96UL * 1024UL * 1024UL)
#define VMCH_MAX_SOURCES 16

typedef struct {
    char name[96];
    char url[384];
} PayloadSource;

static const PayloadSource k_default_sources[] = {
    { "ftpsrv.elf",      "https://github.com/ps5-payload-dev/ftpsrv/releases/download/v0.23/ftpsrv-ps5.elf" },
    { "kstuff.elf",      "https://github.com/EchoStretch/kstuff-ng/releases/download/v1.05/kstuff.elf" },
    { "OnionHEN.elf",    "https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/onionHEN_v1.1.0.elf" },
    { "vrr-on.elf",      "https://github.com/hadobedo/ps5-freesync-vrr-unlock/releases/download/v1.3.9/vrr-on.elf" },
    { "ps5-vicefx.elf",  "https://github.com/windystrife/ps5-vicefx/releases/download/v1.1.2/ps5-vicefx-1.1.2.elf" },
    { "ps5debug-NG.elf", "https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/ps5debug-NG_1.3.5.elf" },
    { "pldmgr.elf",      "https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/pldmgr_v0.6.7.elf" },
    { "vicetuner.elf",   "https://github.com/HSgod/ViceTuner/releases/download/v2.4.4/ViceTuner_v2.4.4.elf" },
    { "wheelpad.elf",    "https://github.com/ThePajaXD/ps5-g29-ffb/releases/download/v0.4.0/wheelpad-ffb.elf" },
};

static int str_ieq_local(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int str_istarts_local(const char *s, const char *prefix) {
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix))
            return 0;
        s++;
        prefix++;
    }
    return 1;
}

static int str_iends_local(const char *s, const char *suffix) {
    if (!s || !suffix) return 0;
    size_t slen = strlen(s), flen = strlen(suffix);
    if (slen < flen) return 0;
    return str_ieq_local(s + slen - flen, suffix);
}

static int is_valid_elf64_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < VMCH_FETCH_MIN_ELF ||
        (unsigned long)st.st_size > VMCH_FETCH_MAX_ELF) {
        fclose(f);
        return 0;
    }
    uint8_t magic[7];
    size_t n = fread(magic, 1, sizeof(magic), f);
    fclose(f);
    return n == sizeof(magic) &&
           magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F' &&
           magic[4] == 2 && magic[5] == 1 && magic[6] == 1;
}

static int is_safe_name_local(const char *name) {
    if (!name || !name[0] || strstr(name, "..") != NULL)
        return 0;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\') return 0;
    }
    return 1;
}

static int stem_matches_local(const char *wanted, const char *cand) {
    if (!is_safe_name_local(cand) || !str_iends_local(cand, ".elf"))
        return 0;
    if (str_iends_local(cand, ".orig.elf") || str_iends_local(cand, ".bak.elf"))
        return 0;
    if (str_ieq_local(wanted, cand))
        return 1;

    const char *stem = NULL;
    if (str_istarts_local(wanted, "ftpsrv")) stem = "ftpsrv";
    else if (str_istarts_local(wanted, "kstuff")) stem = "kstuff";
    else if (str_istarts_local(wanted, "onionhen")) stem = "onionhen";
    else if (str_istarts_local(wanted, "ps5debug")) stem = "ps5debug";
    else if (str_istarts_local(wanted, "vrr-on")) stem = "vrr-on";
    else if (str_istarts_local(wanted, "ps5-vicefx")) stem = "ps5-vicefx";
    else if (str_istarts_local(wanted, "vicetuner")) stem = "vicetuner";
    else if (str_istarts_local(wanted, "pldmgr")) stem = "pldmgr";

    if (stem) {
        size_t slen = strlen(stem);
        if (str_istarts_local(cand, stem)) {
            char c = cand[slen];
            if (c == '.' || c == '-' || c == '_') return 1;
        }
        if (strcmp(stem, "ps5-vicefx") == 0 && str_istarts_local(cand, "vicefx")) {
            char c = cand[6];
            if (c == '.' || c == '-' || c == '_') return 1;
        }
    }
    return 0;
}

static int exists_in_pldmgr_parent(const char *parent_dir, const char *wanted, int skip_lr) {
    DIR *dp = opendir(parent_dir);
    if (!dp) return 0;
    struct dirent *ent;
    int found = 0;
    while (!found && (ent = readdir(dp)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        if (skip_lr && (strcmp(ent->d_name, "local") == 0 || strcmp(ent->d_name, "repo") == 0))
            continue;
        char sub[384];
        snprintf(sub, sizeof(sub), "%s/%s", parent_dir, ent->d_name);
        DIR *subp = opendir(sub);
        if (!subp) continue;
        struct dirent *sent;
        while ((sent = readdir(subp)) != NULL) {
            if (!stem_matches_local(wanted, sent->d_name)) continue;
            char full[448];
            snprintf(full, sizeof(full), "%s/%s", sub, sent->d_name);
            if (is_valid_elf64_file(full)) {
                found = 1;
                break;
            }
        }
        closedir(subp);
    }
    closedir(dp);
    return found;
}

static int payload_already_available(const char *name) {
    char direct[320];
    snprintf(direct, sizeof(direct), "%s/payloads/%s", VMCH_DATA_DIR, name);
    if (is_valid_elf64_file(direct))
        return 1;
    if (exists_in_pldmgr_parent(VMCH_PLDMGR_PAYLOADS_DIR "/local", name, 0) ||
        exists_in_pldmgr_parent(VMCH_PLDMGR_PAYLOADS_DIR, name, 1) ||
        exists_in_pldmgr_parent(VMCH_PLDMGR_PAYLOADS_DIR "/repo", name, 0)) {
        return 1;
    }
    return 0;
}

static int parse_json_field_in_range(const char *start, const char *end,
                                     const char *key, char *out, size_t out_len) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(start, pat);
    if (!p || p >= end) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p || p >= end) return 0;
    p++;
    while (p < end && isspace((unsigned char)*p)) p++;
    if (p >= end || *p != '"') return 0;
    p++;
    size_t i = 0;
    while (p < end && *p != '"' && i + 1 < out_len) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static size_t load_payload_sources(PayloadSource *out, size_t max_items) {
    char cfg_path[256];
    snprintf(cfg_path, sizeof(cfg_path), "%s/payload_sources.json", VMCH_DATA_DIR);
    FILE *f = fopen(cfg_path, "rb");
    if (f) {
        char buf[16384];
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = '\0';

        const char *arr = strstr(buf, "\"payloads\"");
        if (arr) {
            size_t count = 0;
            const char *cur = strchr(arr, '[');
            while (cur && count < max_items) {
                const char *obj = strchr(cur, '{');
                if (!obj) break;
                const char *obj_end = strchr(obj, '}');
                if (!obj_end) break;
                char name[96] = {0};
                char url[384] = {0};
                if (parse_json_field_in_range(obj, obj_end, "name", name, sizeof(name)) &&
                    parse_json_field_in_range(obj, obj_end, "url", url, sizeof(url)) &&
                    is_safe_name_local(name) &&
                    strncmp(url, "https://", 8) == 0) {
                    snprintf(out[count].name, sizeof(out[count].name), "%s", name);
                    snprintf(out[count].url, sizeof(out[count].url), "%s", url);
                    count++;
                }
                cur = obj_end + 1;
            }
            if (count > 0)
                return count;
        }
    }

    size_t def_count = sizeof(k_default_sources) / sizeof(k_default_sources[0]);
    if (def_count > max_items) def_count = max_items;
    memcpy(out, k_default_sources, def_count * sizeof(PayloadSource));
    return def_count;
}

static int download_url_to_file(int http_ctx, int tmpl_id, const char *url, const char *dst_path,
                                int disable_ssl_verify, int *out_status) {
    if (out_status) *out_status = 0;
    int active_tmpl = tmpl_id;
    int temp_tmpl = -1;
    if (disable_ssl_verify) {
        /* Never disable TLS verification on the shared template; isolate the
         * relaxed retry in a one-shot template and delete it immediately after. */
        temp_tmpl = sceHttp2CreateTemplate(http_ctx, "ViceMachine/" VMCH_VERSION, 3, 1);
        if (temp_tmpl < 0)
            return temp_tmpl;
        sceHttp2SetAutoRedirect(temp_tmpl, 1);
        sceHttp2SetConnectTimeOut(temp_tmpl, 8U * 1000U * 1000U);
        sceHttp2SetRecvTimeOut(temp_tmpl, 45U * 1000U * 1000U);
        (void)sceHttp2SslDisableOption(temp_tmpl, 0x01); /* SCE_HTTPS_FLAG_SERVER_VERIFY */
        active_tmpl = temp_tmpl;
    }

    int req_id = sceHttp2CreateRequestWithURL(active_tmpl, "GET", url, 0);
    if (req_id < 0) {
        if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);
        return req_id;
    }

    int rc = sceHttp2SendRequest(req_id, NULL, 0);
    if (rc < 0) {
        sceHttp2DeleteRequest(req_id);
        if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);
        return rc;
    }

    int status = 0;
    rc = sceHttp2GetStatusCode(req_id, &status);
    if (out_status) *out_status = status;
    if (rc < 0 || status != 200) {
        sceHttp2DeleteRequest(req_id);
        if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);
        return rc < 0 ? rc : -status;
    }

    char part_path[384];
    snprintf(part_path, sizeof(part_path), "%s.part", dst_path);
    FILE *out = fopen(part_path, "wb");
    if (!out) {
        sceHttp2DeleteRequest(req_id);
        if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);
        return -errno;
    }

    uint8_t *buf = malloc(VMCH_FETCH_CHUNK);
    if (!buf) {
        fclose(out);
        unlink(part_path);
        sceHttp2DeleteRequest(req_id);
        if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);
        return -ENOMEM;
    }

    size_t total = 0;
    int read_rc = 0;
    while ((read_rc = sceHttp2ReadData(req_id, buf, VMCH_FETCH_CHUNK)) > 0) {
        if (total + (size_t)read_rc > VMCH_FETCH_MAX_ELF) {
            read_rc = -EFBIG;
            break;
        }
        if (fwrite(buf, 1, (size_t)read_rc, out) != (size_t)read_rc) {
            read_rc = -EIO;
            break;
        }
        total += (size_t)read_rc;
    }

    free(buf);
    if (fclose(out) != 0 && read_rc >= 0) {
        read_rc = -EIO;
    }
    sceHttp2DeleteRequest(req_id);
    if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);

    if (read_rc < 0 || total < VMCH_FETCH_MIN_ELF || !is_valid_elf64_file(part_path)) {
        unlink(part_path);
        return read_rc < 0 ? read_rc : -EINVAL;
    }

    if (rename(part_path, dst_path) != 0) {
        unlink(part_path);
        return -errno;
    }
    return 0;
}

void payload_fetcher_sync_missing(PayloadSyncStats *out_stats) {
    PayloadSyncStats stats = {0, 0, 0, 0};
    PayloadSource sources[VMCH_MAX_SOURCES];
    size_t count = load_payload_sources(sources, VMCH_MAX_SOURCES);

    size_t missing_idx[VMCH_MAX_SOURCES];
    size_t missing_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (payload_already_available(sources[i].name)) {
            stats.present++;
        } else {
            missing_idx[missing_count++] = i;
        }
    }

    if (missing_count == 0) {
        installer_log("[VMCH] Payloads check: %d/%zu already available (0 downloads needed)\n",
                      stats.present, count);
        if (out_stats) *out_stats = stats;
        return;
    }

    installer_log("[VMCH] Payloads check: %d present, %zu missing — syncing via HTTPS...\n",
                  stats.present, missing_count);

    mkdir(VMCH_DATA_DIR, 0777);
    mkdir(VMCH_DATA_DIR "/payloads", 0777);

    (void)sceNetInit();
    int net_pool = sceNetPoolCreate("vmch_http2", 64 * 1024, 0);
    int ssl_ctx = (net_pool >= 0) ? sceSslInit(512 * 1024) : -1;
    int http_ctx = (ssl_ctx >= 0) ? sceHttp2Init(net_pool, ssl_ctx, 512 * 1024, 2) : -1;
    int tmpl_id = (http_ctx >= 0) ? sceHttp2CreateTemplate(http_ctx, "ViceMachine/" VMCH_VERSION, 3, 1) : -1;

    if (tmpl_id < 0) {
        installer_log("[VMCH] HTTPS init unavailable (net=%d ssl=%d http=%d tmpl=%d); continuing offline\n",
                      net_pool, ssl_ctx, http_ctx, tmpl_id);
        stats.offline = 1;
        stats.failed = (int)missing_count;
        goto cleanup;
    }

    sceHttp2SetAutoRedirect(tmpl_id, 1);
    sceHttp2SetConnectTimeOut(tmpl_id, 8U * 1000U * 1000U);
    sceHttp2SetRecvTimeOut(tmpl_id, 45U * 1000U * 1000U);

    int consecutive_net_err = 0;
    for (size_t m = 0; m < missing_count; m++) {
        const PayloadSource *src = &sources[missing_idx[m]];
        char dst[320];
        snprintf(dst, sizeof(dst), "%s/payloads/%s", VMCH_DATA_DIR, src->name);

        installer_log("[VMCH] Downloading %s...\n", src->name);
        int status = 0;
        int rc = download_url_to_file(http_ctx, tmpl_id, src->url, dst, 0, &status);
        if (rc < 0 && status == 0) {
            /* Retry once relaxing server CA verification for older PS5 firmware CA bundles. */
            rc = download_url_to_file(http_ctx, tmpl_id, src->url, dst, 1, &status);
        }
        if (rc == 0) {
            stats.downloaded++;
            consecutive_net_err = 0;
            installer_log("[VMCH] Downloaded %s OK\n", src->name);
        } else {
            stats.failed++;
            installer_log("[VMCH] Download failed for %s (rc=0x%08x http=%d)\n",
                          src->name, (unsigned int)rc, status);
            if (status == 0 && ++consecutive_net_err >= 2) {
                installer_log("[VMCH] Console appears offline; skipping remaining downloads\n");
                stats.offline = 1;
                stats.failed += (int)(missing_count - m - 1);
                break;
            }
        }
    }

cleanup:
    if (tmpl_id >= 0) sceHttp2DeleteTemplate(tmpl_id);
    if (http_ctx >= 0) sceHttp2Term(http_ctx);
    if (ssl_ctx >= 0) sceSslTerm(ssl_ctx);
    if (net_pool >= 0) sceNetPoolDestroy(net_pool);

    if (out_stats) *out_stats = stats;
}
