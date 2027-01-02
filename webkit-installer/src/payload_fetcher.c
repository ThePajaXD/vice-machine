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
    char sha256[65];
} PayloadSource;

static const PayloadSource k_default_sources[] = {
    { "ftpsrv.elf",
      "https://github.com/ps5-payload-dev/ftpsrv/releases/download/v0.23/ftpsrv-ps5.elf",
      "93a20d6279e41af4a3d7c5d19edfa7954711a30e6dee921f7a33f3e447ef2ab9" },
    { "kstuff.elf",
      "https://github.com/Pharaoh2k/kstuff-ng-p2k/releases/download/v1.06-p2k.5/kstuff-ng-p2k-1.06.5.elf",
      "525a4442100db8cf5ff9b1b32470554d205b5510a7243d945cffb85f3282281b" },
    { "OnionHEN.elf",
      "https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/onionHEN_v1.1.0.elf",
      "a88f144b6b4b9c034ed54589be2193dcfa05c913f7391f5071ed78d5b5c36b67" },
    { "vrr-on.elf",
      "https://github.com/hadobedo/ps5-freesync-vrr-unlock/releases/download/v1.3.9/vrr-on.elf",
      "a18dd334050eabc896860fbd40d8dd841ce79e17f542339af77b948811efe592" },
    { "ps5-vicefx.elf",
      "https://github.com/windystrife/ps5-vicefx/releases/download/v1.1.2/ps5-vicefx-1.1.2.elf",
      "cf5eff9bae0304ed0cdcc5754f220e74360007a3027e7c26048a41e4bbafe461" },
    { "ps5debug-NG.elf",
      "https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/ps5debug-NG_1.3.5.elf",
      "a71392faca9a02439973f82daac72180f22a1bae1054b6f3d8dae81af22bddf1" },
    { "pldmgr.elf",
      "https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/pldmgr_v0.6.7.elf",
      "08a7d721f2f266f292cbb13d64d6b1e21f671b75e8d7c87b2cb098e9ccb844fb" },
    { "vicetuner.elf",
      "https://github.com/HSgod/ViceTuner/releases/download/v2.4.4/ViceTuner_v2.4.4.elf",
      "ec3637ce619dadb31b15e117c5bb8e8ac5e974dfebf4fa6d5f79ea151549447c" },
    { "wheelpad.elf",
      "https://github.com/ThePajaXD/ps5-g29-ffb/releases/download/v0.4.2/wheelpad-ffb.elf",
      "b4cf3b3f71082f2f57f0719a1b5fd6f75cfaeb4913c24a0dd4cf950d58dd1257" },
    { "VI.QSSR.elf",
      "https://github.com/Clippy95/VI.QSSR/releases/download/b12/VI.QSSR.elf",
      "fbcb1f8e3ba0e25fd12bd87abbd3c33448cd9248eaf557f1b90c16eefe58962c" },
    { "leonida-ee.elf",
      "https://github.com/lowbit/leonida-enhanced-edition/releases/download/v3.4.0/leonida-ee.elf",
      "5994fbde04a2a5e1a50f6e4f4d50e375d262ebe34827c6572c6fc8f7f4e029d1" },
    { "klogsrv.elf",
      "https://github.com/ps5-payload-dev/klogsrv/releases/download/v0.9/klogsrv-ps5.elf",
      "e828ec144231f81547cb58bc7d2c396fa984be0c2295f31364b58017816dcceb" },
};

/* Minimal clean-room FIPS 180-4 SHA-256 for streaming payload integrity verification. */
typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} VmchSha256;

static const uint32_t k_sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static inline uint32_t sha256_rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(VmchSha256 *ctx, const uint8_t block[64]) {
    uint32_t m[64];
    for (int i = 0; i < 16; i++) {
        m[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = sha256_rotr(m[i - 15], 7) ^ sha256_rotr(m[i - 15], 18) ^ (m[i - 15] >> 3);
        uint32_t s1 = sha256_rotr(m[i - 2], 17) ^ sha256_rotr(m[i - 2], 19) ^ (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = sha256_rotr(e, 6) ^ sha256_rotr(e, 11) ^ sha256_rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + k_sha256_k[i] + m[i];
        uint32_t S0 = sha256_rotr(a, 2) ^ sha256_rotr(a, 13) ^ sha256_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_init(VmchSha256 *ctx) {
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
}

static void sha256_update(VmchSha256 *ctx, const uint8_t *in, size_t len) {
    for (size_t i = 0; i < len; i++) {
        ctx->data[ctx->datalen++] = in[i];
        if (ctx->datalen == 64) {
            sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

static void sha256_final_hex(VmchSha256 *ctx, char out_hex[65]) {
    size_t i = ctx->datalen;
    ctx->data[i++] = 0x80;
    if (i > 56) {
        while (i < 64) ctx->data[i++] = 0;
        sha256_transform(ctx, ctx->data);
        i = 0;
    }
    while (i < 56) ctx->data[i++] = 0;
    ctx->bitlen += (uint64_t)ctx->datalen * 8ULL;
    for (int j = 0; j < 8; j++) {
        ctx->data[63 - j] = (uint8_t)((ctx->bitlen >> (j * 8)) & 0xffu);
    }
    sha256_transform(ctx, ctx->data);
    static const char hex[] = "0123456789abcdef";
    for (int j = 0; j < 8; j++) {
        uint32_t w = ctx->state[j];
        for (int b = 0; b < 4; b++) {
            uint8_t byte = (uint8_t)((w >> ((3 - b) * 8)) & 0xffu);
            out_hex[(j * 4 + b) * 2] = hex[(byte >> 4) & 0xfu];
            out_hex[(j * 4 + b) * 2 + 1] = hex[byte & 0xfu];
        }
    }
    out_hex[64] = '\0';
}

static int is_valid_sha256_hex(const char *s) {
    if (!s || strlen(s) != 64) return 0;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)s[i])) return 0;
    }
    return 1;
}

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
    else if (str_istarts_local(wanted, "wheelpad")) stem = "wheelpad";
    else if (str_istarts_local(wanted, "vi.qssr")) stem = "vi.qssr";
    else if (str_istarts_local(wanted, "leonida-ee")) stem = "leonida-ee";
    else if (str_istarts_local(wanted, "klogsrv")) stem = "klogsrv";
    else if (str_istarts_local(wanted, "leonidaloader")) stem = "leonidaloader";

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
        return 0;
    }

    /* Generic stem fallback: strip ".elf" from wanted and require boundary. */
    size_t wlen = strlen(wanted);
    if (wlen > 4 && str_iends_local(wanted, ".elf")) {
        char gen[96];
        size_t copy = wlen - 4;
        if (copy >= sizeof(gen)) copy = sizeof(gen) - 1;
        memcpy(gen, wanted, copy);
        gen[copy] = '\0';
        if (str_istarts_local(cand, gen)) {
            char c = cand[copy];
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
        int sub_n = snprintf(sub, sizeof(sub), "%s/%s", parent_dir, ent->d_name);
        if (sub_n < 0 || (size_t)sub_n >= sizeof(sub)) continue;
        DIR *subp = opendir(sub);
        if (!subp) continue;
        struct dirent *sent;
        while ((sent = readdir(subp)) != NULL) {
            if (!stem_matches_local(wanted, sent->d_name)) continue;
            char full[768];
            int full_n = snprintf(full, sizeof(full), "%s/%s", sub, sent->d_name);
            if (full_n < 0 || (size_t)full_n >= sizeof(full)) continue;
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
    size_t pat_len = (size_t)snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = start;
    while (p < end && (p = strstr(p, pat)) != NULL && p < end) {
        const char *q = p + pat_len;
        while (q < end && isspace((unsigned char)*q)) q++;
        if (q < end && *q == ':') {
            q++;
            while (q < end && isspace((unsigned char)*q)) q++;
            if (q >= end || *q != '"') return 0;
            q++;
            size_t i = 0;
            while (q < end && *q != '"' && i + 1 < out_len) {
                if (*q == '\\' && q + 1 < end) q++;
                out[i++] = *q++;
            }
            out[i] = '\0';
            return i > 0;
        }
        p += pat_len;
    }
    return 0;
}

static size_t load_payload_sources(PayloadSource *out, size_t max_items) {
    char cfg_path[256];
    snprintf(cfg_path, sizeof(cfg_path), "%s/payload_sources.json", VMCH_DATA_DIR);
    FILE *f = fopen(cfg_path, "rb");
    if (f) {
        char *buf = malloc(16384);
        size_t n = buf ? fread(buf, 1, 16384 - 1, f) : 0;
        fclose(f);
        if (buf) {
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
                    char sha[65] = {0};
                    if (parse_json_field_in_range(obj, obj_end, "name", name, sizeof(name)) &&
                        parse_json_field_in_range(obj, obj_end, "url", url, sizeof(url)) &&
                        is_safe_name_local(name) &&
                        strncmp(url, "https://", 8) == 0) {
                        snprintf(out[count].name, sizeof(out[count].name), "%s", name);
                        snprintf(out[count].url, sizeof(out[count].url), "%s", url);
                        if (parse_json_field_in_range(obj, obj_end, "sha256", sha, sizeof(sha)) &&
                            is_valid_sha256_hex(sha)) {
                            snprintf(out[count].sha256, sizeof(out[count].sha256), "%s", sha);
                        } else {
                            out[count].sha256[0] = '\0';
                        }
                        count++;
                    }
                    cur = obj_end + 1;
                }
                if (count > 0) {
                    free(buf);
                    return count;
                }
            }
            free(buf);
        }
    }

    size_t def_count = sizeof(k_default_sources) / sizeof(k_default_sources[0]);
    if (def_count > max_items) def_count = max_items;
    memcpy(out, k_default_sources, def_count * sizeof(PayloadSource));
    return def_count;
}

static int download_url_to_file(int http_ctx, int tmpl_id, const char *url, const char *dst_path,
                                const char *expected_sha256, int disable_ssl_verify, int *out_status) {
    if (out_status) *out_status = 0;
    int active_tmpl = tmpl_id;
    int temp_tmpl = -1;
    if (disable_ssl_verify) {
        /* Never disable TLS verification without an exact pinned SHA-256 digest. */
        if (!is_valid_sha256_hex(expected_sha256))
            return -EACCES;
        /* Isolate the relaxed retry in a one-shot template and delete it immediately after. */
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
    int part_n = snprintf(part_path, sizeof(part_path), "%s.part", dst_path);
    if (part_n < 0 || (size_t)part_n >= sizeof(part_path)) {
        sceHttp2DeleteRequest(req_id);
        if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);
        return -ENAMETOOLONG;
    }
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

    VmchSha256 sha;
    int verify_sha = is_valid_sha256_hex(expected_sha256);
    if (verify_sha) sha256_init(&sha);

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
        if (verify_sha) sha256_update(&sha, buf, (size_t)read_rc);
        total += (size_t)read_rc;
    }

    free(buf);
    if (read_rc >= 0 && (fflush(out) != 0 || fsync(fileno(out)) != 0)) {
        read_rc = -EIO;
    }
    if (fclose(out) != 0 && read_rc >= 0) {
        read_rc = -EIO;
    }
    sceHttp2DeleteRequest(req_id);
    if (temp_tmpl >= 0) sceHttp2DeleteTemplate(temp_tmpl);

    if (read_rc < 0 || total < VMCH_FETCH_MIN_ELF || !is_valid_elf64_file(part_path)) {
        unlink(part_path);
        return read_rc < 0 ? read_rc : -EINVAL;
    }

    if (verify_sha) {
        char got_hex[65];
        sha256_final_hex(&sha, got_hex);
        if (!str_ieq_local(got_hex, expected_sha256)) {
            installer_log("[VMCH] SHA-256 mismatch for %s (got %.12s != expected %.12s)\n",
                          dst_path, got_hex, expected_sha256);
            unlink(part_path);
            return -EILSEQ;
        }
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
        int rc = download_url_to_file(http_ctx, tmpl_id, src->url, dst, src->sha256, 0, &status);
        if (rc < 0 && status == 0 && is_valid_sha256_hex(src->sha256)) {
            /* Retry once relaxing CA verification ONLY when a pinned SHA-256 guards integrity. */
            rc = download_url_to_file(http_ctx, tmpl_id, src->url, dst, src->sha256, 1, &status);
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
