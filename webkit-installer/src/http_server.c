/*
 * Vice Machine WebKit Installer (VMCH00001) — HTTP Server
 * Author: @ThePajaXD (MIT License)
 *
 * Serves embedded offline AppCache assets from file_registry.c on port 18184
 * and handles /install, /version, /logs, /clear-webkit-data (guarded), /exit.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>
#include <microhttpd.h>
#include <ps5/kernel.h>

#include "vicemachine.h"
#include "http_server.h"
#include "file_registry.h"
#include "inflate.h"
#include "app_installer.h"
#include "payload_fetcher.h"
#include "webkit_cleaner.h"
#include "simulate_corrupt.h"

extern int sceAppInstUtilInitialize(void);
extern int sceAppInstUtilTerminate(void);
extern int sceAppInstUtilAppInstallAll(void *);

static uint8_t *load_png_file_bytes(const char *src_path, size_t *out_size) {
    static const uint8_t png_magic[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    struct stat st;

    if (stat(src_path, &st) != 0 || st.st_size < 64 || st.st_size > 4 * 1024 * 1024)
        return NULL;

    FILE *in = fopen(src_path, "rb");
    if (!in)
        return NULL;

    uint8_t *buf = malloc((size_t)st.st_size);
    if (!buf) {
        fclose(in);
        return NULL;
    }
    if (fread(buf, 1, (size_t)st.st_size, in) != (size_t)st.st_size) {
        free(buf);
        fclose(in);
        return NULL;
    }
    fclose(in);

    if (memcmp(buf, png_magic, sizeof(png_magic)) != 0) {
        installer_log("[VMCH] Ignoring %s (invalid PNG header)\n", src_path);
        free(buf);
        return NULL;
    }

    *out_size = (size_t)st.st_size;
    return buf;
}

/* Optional user-supplied Home Screen icon at /data/vice_machine/icon0.png.
 * Keeps the public repository 100% clean-room while letting users customize
 * the installed VMCH00001 tile natively through Orbis AppInstUtil. */
static void apply_custom_icon_if_present(void) {
    const char *src_path = VMCH_DATA_DIR "/icon0.png";
    const char *dst_path = "/user/app/" VMCH_TITLE_ID "/sce_sys/icon0.png";
    size_t icon_size = 0;

    uint8_t *buf = load_png_file_bytes(src_path, &icon_size);
    if (!buf)
        return;

    char part_path[384];
    int pn = snprintf(part_path, sizeof(part_path), "%s.part", dst_path);
    if (pn <= 0 || (size_t)pn >= sizeof(part_path)) {
        free(buf);
        return;
    }

    FILE *out = fopen(part_path, "wb");
    if (!out) {
        installer_log("[VMCH] Failed to open %s for custom icon\n", part_path);
        free(buf);
        return;
    }
    int wrote_ok = (fwrite(buf, 1, icon_size, out) == icon_size) &&
                   (fflush(out) == 0) && (fsync(fileno(out)) == 0);
    if (fclose(out) != 0)
        wrote_ok = 0;
    free(buf);
    if (!wrote_ok || rename(part_path, dst_path) != 0) {
        unlink(part_path);
        installer_log("[VMCH] Failed atomic write applying custom icon to %s\n", dst_path);
        return;
    }

    if (sceAppInstUtilInitialize() != 0)
        return;

    int (*install_title_dir)(const char *, const char *, void *) = NULL;
    uint32_t handle = 0;
    if (!kernel_dynlib_handle(-1, "libSceAppInstUtil.sprx", &handle)) {
        install_title_dir = (void *)kernel_dynlib_resolve(-1, handle, "Wudg3Xe3heE");
    }
    int rc = install_title_dir ? install_title_dir(VMCH_TITLE_ID, "/user/app/", NULL)
                               : sceAppInstUtilAppInstallAll(NULL);
    sceAppInstUtilTerminate();
    installer_log("[VMCH] Applied custom icon from %s (rc=%d)\n", src_path, rc);
}

/* Write a single embedded /bootstrap/... file into /data/vice_machine/ ONLY
 * if the destination does not already exist (never overwrites user edits). */
static void bootstrap_file_if_missing(const char *reg_path, const char *dst_path) {
    struct stat st;
    if (stat(dst_path, &st) == 0 && st.st_size > 0)
        return;

    const FileEntry *entry = file_registry_find(reg_path);
    if (!entry)
        return;

    const unsigned char *buf = entry->data;
    size_t len = entry->size;
    unsigned char *inflated = NULL;
    if (entry->compressed) {
        inflated = malloc(entry->orig_size + 1);
        if (!inflated)
            return;
        unsigned long destlen = entry->orig_size;
        unsigned long sourcelen = entry->size;
        if (puff(inflated, &destlen, entry->data, &sourcelen) != 0) {
            free(inflated);
            return;
        }
        buf = inflated;
        len = (size_t)destlen;
    }

    char part_path[384];
    int pn = snprintf(part_path, sizeof(part_path), "%s.part", dst_path);
    if (pn <= 0 || (size_t)pn >= sizeof(part_path)) {
        free(inflated);
        return;
    }

    FILE *out = fopen(part_path, "wb");
    if (out) {
        size_t wrote = fwrite(buf, 1, len, out);
        int sync_ok = (wrote == len) && (fflush(out) == 0) && (fsync(fileno(out)) == 0);
        int close_rc = fclose(out);
        if (sync_ok && close_rc == 0 && rename(part_path, dst_path) == 0) {
            installer_log("[VMCH] Bootstrapped %s (%zu bytes)\n", dst_path, len);
        } else {
            unlink(part_path);
        }
    }
    free(inflated);
}

/* Touch an empty marker file only if neither it nor conflicting markers exist. */
static void touch_flag_if_clean(const char *path, const char *conflict1, const char *conflict2) {
    struct stat st;
    if (stat(path, &st) == 0)
        return;
    if (conflict1 && stat(conflict1, &st) == 0)
        return;
    if (conflict2 && stat(conflict2, &st) == 0)
        return;
    FILE *f = fopen(path, "wb");
    if (f) {
        fclose(f);
        installer_log("[VMCH] Created flag %s\n", path);
    }
}

/* Zero-PC first-time setup: create /data/vice_machine/{profiles,payloads},
 * /data/viceFx, /data/VI-QSSR, and /data/ps5-vrr-unlock, seeding default
 * config.json, 6 profile templates, surgical Game graphics (7 rows),
 * QSSR settings.txt, payload_sources.json, and VRR lfc-takeover without
 * touching any existing user configuration. */
static void bootstrap_vice_machine_data_dir(void) {
    mkdir(VMCH_DATA_DIR, 0777);
    mkdir(VMCH_DATA_DIR "/profiles", 0777);
    mkdir(VMCH_DATA_DIR "/payloads", 0777);
    mkdir("/data/viceFx", 0777);
    mkdir("/data/VI-QSSR", 0777);
    mkdir("/data/ps5-vrr-unlock", 0777);

    bootstrap_file_if_missing("/bootstrap/config.json", VMCH_DATA_DIR "/config.json");
    bootstrap_file_if_missing("/bootstrap/payload_sources.json", VMCH_DATA_DIR "/payload_sources.json");
    bootstrap_file_if_missing("/bootstrap/01_qssr_clean.txt",
                              VMCH_DATA_DIR "/profiles/01_qssr_clean.txt");
    bootstrap_file_if_missing("/bootstrap/02_qssr_g29_wheel.txt",
                              VMCH_DATA_DIR "/profiles/02_qssr_g29_wheel.txt");
    bootstrap_file_if_missing("/bootstrap/03_qssr_leonida_mod.txt",
                              VMCH_DATA_DIR "/profiles/03_qssr_leonida_mod.txt");
    bootstrap_file_if_missing("/bootstrap/04_orbis_clean.txt",
                              VMCH_DATA_DIR "/profiles/04_orbis_clean.txt");
    bootstrap_file_if_missing("/bootstrap/ps5-fg-game-graphics.txt",
                              "/data/viceFx/ps5-fg-game-graphics.txt");
    bootstrap_file_if_missing("/bootstrap/qssr-settings.txt",
                              "/data/VI-QSSR/settings.txt");
    touch_flag_if_clean("/data/ps5-vrr-unlock/lfc-takeover",
                        "/data/ps5-vrr-unlock/lfc-native",
                        "/data/ps5-vrr-unlock/lfc-takeover.disabled");
}

#define CORS_ORIGIN "*"

atomic_int http_keep_running = 1;
atomic_int install_completed = 0;
atomic_int webkit_data_cleared = 0;
static atomic_int active_log_waiters = 0;
static atomic_int sync_in_progress = 0;

static int firmware_supported(struct MHD_Connection *conn) {
    const char *ua = MHD_lookup_connection_value(conn, MHD_HEADER_KIND, "User-Agent");
    const char *ps5 = ua ? strstr(ua, "PlayStation 5/") : NULL;
    const char *fw_arg = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "fw");
    float fw = ps5 ? strtof(ps5 + 14, NULL) : (fw_arg ? strtof(fw_arg, NULL) : 0.0f);
    if (fw == 0.0f) return 1; /* desktop preview */
    return fw >= VMCH_MIN_CACHE_FW && fw <= VMCH_MAX_CACHE_FW;
}

static void add_cors_headers(struct MHD_Response *resp) {
    MHD_add_response_header(resp, "Access-Control-Allow-Origin", CORS_ORIGIN);
}

static const FileEntry *registry_lookup(const char *url) {
    if (strcmp(url, ROUTE_INDEX) == 0)
        return file_registry_find(ROUTE_INDEX_HTML);
    return file_registry_find(url);
}

enum MHD_Result http_on_request(void *cls, struct MHD_Connection *conn,
                                const char *url, const char *method,
                                const char *version, const char *upload_data,
                                size_t *upload_data_size, void **con_cls) {
    (void)cls;
    (void)version;
    (void)upload_data;
    (void)upload_data_size;

    if (strcmp(method, "OPTIONS") == 0) {
        struct MHD_Response *resp =
            MHD_create_response_from_buffer(0, NULL, MHD_RESPMEM_PERSISTENT);
        add_cors_headers(resp);
        MHD_add_response_header(resp, "Access-Control-Allow-Methods", "GET, OPTIONS");
        MHD_add_response_header(resp, "Access-Control-Allow-Headers", "Content-Type");
        enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_OK, resp);
        MHD_destroy_response(resp);
        return ret;
    }

    if (*con_cls == NULL) {
        *con_cls = (void *)1;
        return MHD_YES;
    }

    struct MHD_Response *resp = NULL;
    int http_status = MHD_HTTP_OK;
    int allow_cors = 1;
    int cache_allowed = firmware_supported(conn);
    int entry_page = strcmp(url, ROUTE_INDEX) == 0 || strcmp(url, ROUTE_INDEX_HTML) == 0;

    if (strcmp(url, ROUTE_SYNC_PAYLOADS) == 0) {
        allow_cors = 0;
        if (atomic_exchange(&sync_in_progress, 1) != 0) {
            const char *busy = "{\"error\":\"sync_in_progress\"}\n";
            resp = MHD_create_response_from_buffer(strlen(busy), (void *)busy,
                                                   MHD_RESPMEM_PERSISTENT);
            MHD_add_response_header(resp, "Content-Type", "application/json");
            http_status = MHD_HTTP_CONFLICT;
        } else {
            bootstrap_vice_machine_data_dir();
            PayloadSyncStats stats;
            payload_fetcher_sync_missing(&stats);
            atomic_store(&sync_in_progress, 0);
            char body[160];
            int n = snprintf(body, sizeof(body),
                             "{\"present\":%d,\"downloaded\":%d,\"failed\":%d,\"offline\":%d}\n",
                             stats.present, stats.downloaded, stats.failed, stats.offline);
            size_t blen = (n > 0) ? ((size_t)n < sizeof(body) ? (size_t)n : sizeof(body) - 1) : 0;
            resp = MHD_create_response_from_buffer(blen, body,
                                                   MHD_RESPMEM_MUST_COPY);
            MHD_add_response_header(resp, "Content-Type", "application/json");
            http_status = MHD_HTTP_OK;
        }
    } else if (strcmp(url, ROUTE_INSTALL) == 0) {
        allow_cors = 0;
        int err = installer_install_app_if_needed();
        if (err == 0) {
            bootstrap_vice_machine_data_dir();
            apply_custom_icon_if_present();
            installer_log("[VMCH] VMCH00001 installed. Stopping server...\n");
            resp = MHD_create_response_from_buffer(2, (void *)"OK",
                                                   MHD_RESPMEM_PERSISTENT);
            MHD_add_response_header(resp, "Content-Type", "text/plain");
            http_status = MHD_HTTP_OK;
            atomic_store(&install_completed, 1);
            atomic_store(&http_keep_running, 0);
        } else {
            installer_log("[VMCH] App install failed (%d). Staying up.\n", err);
            const char *fail = "Install failed";
            resp = MHD_create_response_from_buffer(strlen(fail), (void *)fail,
                                                   MHD_RESPMEM_PERSISTENT);
            MHD_add_response_header(resp, "Content-Type", "text/plain");
            http_status = MHD_HTTP_INTERNAL_SERVER_ERROR;
        }
    } else if (strcmp(url, ROUTE_EXIT) == 0) {
        allow_cors = 0;
        installer_log("[VMCH] Exit requested by client. Stopping server...\n");
        resp = MHD_create_response_from_buffer(2, (void *)"OK",
                                               MHD_RESPMEM_PERSISTENT);
        MHD_add_response_header(resp, "Content-Type", "text/plain");
        http_status = MHD_HTTP_OK;
        atomic_store(&http_keep_running, 0);
    } else if (strcmp(url, ROUTE_VERSION) == 0) {
        resp = MHD_create_response_from_buffer(strlen(VMCH_FULL_VERSION),
                                               (void *)VMCH_FULL_VERSION,
                                               MHD_RESPMEM_PERSISTENT);
        MHD_add_response_header(resp, "Content-Type", "text/plain");
        extern int sceUserServiceGetForegroundUser(int *);
        int uid = -1;
        if (sceUserServiceGetForegroundUser(&uid) == 0 && uid > 0) {
            char uid_hdr[32];
            snprintf(uid_hdr, sizeof(uid_hdr), "%08x", (unsigned int)uid);
            MHD_add_response_header(resp, "X-User-Id", uid_hdr);
        }
    } else if (strcmp(url, "/logs") == 0) {
        const char *pos_str = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "pos");
        size_t pos = 0;
        if (pos_str) pos = (size_t)strtoull(pos_str, NULL, 10);

        /* Reserve at least 2 of 4 MHD pool threads for /install and assets. */
        if (atomic_fetch_add(&active_log_waiters, 1) >= 2) {
            atomic_fetch_sub(&active_log_waiters, 1);
            resp = MHD_create_response_from_buffer(0, NULL, MHD_RESPMEM_PERSISTENT);
            char pos_hdr[64];
            snprintf(pos_hdr, sizeof(pos_hdr), "%zu", pos);
            MHD_add_response_header(resp, "X-Log-Pos", pos_hdr);
            MHD_add_response_header(resp, "Content-Type", "text/plain");
        } else {
            char *logs = malloc(16384 + 64);
            if (logs) {
                size_t copied = installer_wait_logs(&pos, logs, 16384);
                resp = MHD_create_response_from_buffer(copied, (void *)logs, MHD_RESPMEM_MUST_FREE);
                char pos_hdr[64];
                snprintf(pos_hdr, sizeof(pos_hdr), "%zu", pos);
                MHD_add_response_header(resp, "X-Log-Pos", pos_hdr);
                MHD_add_response_header(resp, "Content-Type", "text/plain");
            } else {
                const char *oom = "500 Internal Server Error\n";
                resp = MHD_create_response_from_buffer(strlen(oom), (void *)oom,
                                                       MHD_RESPMEM_PERSISTENT);
                http_status = MHD_HTTP_INTERNAL_SERVER_ERROR;
            }
            atomic_fetch_sub(&active_log_waiters, 1);
        }
    } else if (strcmp(url, ROUTE_CLEAR_WEBKIT_DATA) == 0) {
        allow_cors = 0;
        /* Explicit confirmation token prevents accidental wiping of shared
         * WebKit AppCache (WKAL00001 / LITE00001 / PMCH00001). */
        const char *confirm = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "confirm");
        if (!confirm || strcmp(confirm, "all-webkit-apps") != 0) {
            const char *msg = "Missing confirm=all-webkit-apps parameter\n";
            resp = MHD_create_response_from_buffer(strlen(msg), (void *)msg,
                                                   MHD_RESPMEM_PERSISTENT);
            MHD_add_response_header(resp, "Content-Type", "text/plain");
            http_status = MHD_HTTP_BAD_REQUEST;
        } else {
            int err = installer_clear_webkit_data();
            if (err == 0) {
                installer_log("[VMCH] WebKit data cleared. Re-launching browser.\n");
                simulate_on_clear_success();
                resp = MHD_create_response_from_buffer(2, (void *)"OK",
                                                       MHD_RESPMEM_PERSISTENT);
                MHD_add_response_header(resp, "Content-Type", "text/plain");
                http_status = MHD_HTTP_OK;
                atomic_store(&webkit_data_cleared, 1);
            } else {
                installer_log("[VMCH] WebKit data clear failed.\n");
                const char *fail = "Clear failed";
                resp = MHD_create_response_from_buffer(strlen(fail), (void *)fail,
                                                       MHD_RESPMEM_PERSISTENT);
                MHD_add_response_header(resp, "Content-Type", "text/plain");
                http_status = MHD_HTTP_INTERNAL_SERVER_ERROR;
            }
        }
    } else {
        size_t custom_icon_size = 0;
        uint8_t *custom_icon = NULL;
        if (strcmp(url, ROUTE_BRAND_ICON) == 0) {
            /* Prefer lightweight 128x128 brand-icon.png (64 KiB RGBA in WebKit)
             * before falling back to full 512x512 icon0.png. */
            custom_icon = load_png_file_bytes(VMCH_DATA_DIR "/brand-icon.png", &custom_icon_size);
            if (!custom_icon) {
                custom_icon = load_png_file_bytes(VMCH_DATA_DIR "/icon0.png", &custom_icon_size);
            }
        }
        if (custom_icon) {
            installer_log("[HTTP] Serving custom WebKit brand icon (%zu bytes)\n",
                          custom_icon_size);
            resp = MHD_create_response_from_buffer(custom_icon_size, custom_icon,
                                                   MHD_RESPMEM_MUST_FREE);
            MHD_add_response_header(resp, "Content-Type", "image/png");
            MHD_add_response_header(resp, "Cache-Control", "no-cache, must-revalidate");
        } else {
        const FileEntry *entry = registry_lookup(url);
        if (entry) {
            if (strcmp(url, ROUTE_INDEX) != 0 && strcmp(url, "/logs") != 0) {
                installer_log("[HTTP] Serving %s (%u bytes)\n", url, entry->size);
            }
            void *payload = (void *)entry->data;
            size_t payload_size = entry->size;
            enum MHD_ResponseMemoryMode mem_mode = MHD_RESPMEM_PERSISTENT;
            unsigned char *decompressed = NULL;

            if (entry->compressed) {
                decompressed = malloc(entry->orig_size + 1);
                if (!decompressed) {
                    const char *oom = "503 Out of Memory\n";
                    resp = MHD_create_response_from_buffer(strlen(oom), (void *)oom,
                                                           MHD_RESPMEM_PERSISTENT);
                    MHD_add_response_header(resp, "Content-Type", "text/plain");
                    add_cors_headers(resp);
                    enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_SERVICE_UNAVAILABLE, resp);
                    MHD_destroy_response(resp);
                    return ret;
                }
                unsigned long destlen = entry->orig_size;
                unsigned long sourcelen = entry->size;
                int err = puff(decompressed, &destlen, entry->data, &sourcelen);
                if (err != 0) {
                    free(decompressed);
                    const char *bad = "500 Inflate Error\n";
                    resp = MHD_create_response_from_buffer(strlen(bad), (void *)bad,
                                                           MHD_RESPMEM_PERSISTENT);
                    MHD_add_response_header(resp, "Content-Type", "text/plain");
                    add_cors_headers(resp);
                    enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, resp);
                    MHD_destroy_response(resp);
                    return ret;
                }
                decompressed[destlen] = '\0';
                payload = decompressed;
                payload_size = destlen;
                mem_mode = MHD_RESPMEM_MUST_FREE;
            }

            simulate_corrupt_manifest(url, &payload, &payload_size, &mem_mode);

            if (entry_page && !cache_allowed) {
                char *copy = malloc(payload_size + 64);
                if (!copy) {
                    if (mem_mode == MHD_RESPMEM_MUST_FREE) free(payload);
                    return MHD_NO;
                }
                memcpy(copy, payload, payload_size);
                copy[payload_size] = '\0';
                if (mem_mode == MHD_RESPMEM_MUST_FREE) free(payload);
                payload = copy;
                mem_mode = MHD_RESPMEM_MUST_FREE;
                char *attribute = strstr(copy, " manifest=\"/cache.appcache\"");
                if (attribute) memset(attribute, ' ', strlen(" manifest=\"/cache.appcache\""));
            }

            resp = MHD_create_response_from_buffer(payload_size, payload, mem_mode);
            MHD_add_response_header(resp, "Content-Type", entry->content_type);
            if (strcmp(url, ROUTE_CACHE_MANIFEST) == 0 ||
                strstr(entry->content_type, "text/html") != NULL) {
                MHD_add_response_header(resp, "Cache-Control", "no-cache, must-revalidate");
            }
        } else {
            const char *not_found = "404 Not Found\n";
            resp = MHD_create_response_from_buffer(strlen(not_found), (void *)not_found,
                                                   MHD_RESPMEM_PERSISTENT);
            MHD_add_response_header(resp, "Content-Type", "text/plain");
            http_status = MHD_HTTP_NOT_FOUND;
        }
        }
    }

    if (!resp)
        return MHD_NO;

    if (allow_cors)
        add_cors_headers(resp);
    enum MHD_Result ret = MHD_queue_response(conn, http_status, resp);
    MHD_destroy_response(resp);
    return ret;
}
