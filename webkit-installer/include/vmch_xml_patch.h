#pragma once
/*
 * Vice Machine — Lightweight One-Shot XML Game Patcher (Zero Resident RAM)
 * Author: @ThePajaXD (MIT License)
 *
 * Clean-room parser for GoldHEN/OnionHEN XML game patch files + JSON toggle
 * state files. Runs once right after launching a title when OnionHEN is
 * skipped (skip_hen: true), verifies TitleID + AppVer + mapped ELF memory,
 * applies enabled byte writes via callback (mdbg_copyin on PS5), and exits
 * with zero background threads or resident memory footprint.
 */

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VMCH_XML_MIN_ADDR 0x00400000ULL
#define VMCH_XML_MAX_ADDR 0x40000000ULL
#define VMCH_XML_MAX_LINE_BYTES 2048U

typedef int (*vmch_patch_write_fn)(void *ctx, uint64_t addr, const uint8_t *bytes, size_t len);

typedef struct {
    int patches_matched;
    int lines_applied;
    int lines_failed;
} VmchXmlPatchStats;

static inline int vmch_xml_ieq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static inline int vmch_xml_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Extract an XML attribute value (e.g. Name="...") from [tag_start, tag_end),
 * requiring a boundary before attr_name so "Ver" never matches "AppVer". */
static inline int vmch_xml_extract_attr(const char *tag_start, const char *tag_end,
                                        const char *attr_name, char *out, size_t out_cap) {
    if (!tag_start || !tag_end || !attr_name || !out || out_cap == 0)
        return 0;
    out[0] = '\0';
    size_t alen = strlen(attr_name);
    const char *p = tag_start;
    while (p < tag_end) {
        const char *hit = strstr(p, attr_name);
        if (!hit || hit + alen >= tag_end)
            return 0;
        int left_ok = (hit == tag_start) || isspace((unsigned char)hit[-1]) || hit[-1] == '<';
        const char *q = hit + alen;
        while (q < tag_end && isspace((unsigned char)*q)) q++;
        if (left_ok && q < tag_end && *q == '=') {
            q++;
            while (q < tag_end && isspace((unsigned char)*q)) q++;
            if (q >= tag_end || (*q != '"' && *q != '\''))
                return 0;
            char quote = *q++;
            size_t i = 0;
            while (q < tag_end && *q != quote) {
                char ch = *q++;
                if (ch == '&') {
                    if (q + 4 <= tag_end && strncmp(q, "amp;", 4) == 0) {
                        ch = '&'; q += 4;
                    } else if (q + 3 <= tag_end && strncmp(q, "lt;", 3) == 0) {
                        ch = '<'; q += 3;
                    } else if (q + 3 <= tag_end && strncmp(q, "gt;", 3) == 0) {
                        ch = '>'; q += 3;
                    } else if (q + 5 <= tag_end && strncmp(q, "quot;", 5) == 0) {
                        ch = '"'; q += 5;
                    } else if (q + 5 <= tag_end && strncmp(q, "apos;", 5) == 0) {
                        ch = '\''; q += 5;
                    }
                }
                if (i + 1 >= out_cap)
                    return 0;
                out[i++] = ch;
            }
            out[i] = '\0';
            return (q < tag_end && *q == quote) ? 1 : 0;
        }
        p = hit + 1;
    }
    return 0;
}

static inline int vmch_xml_json_key_is_true(const char *obj_start, const char *obj_end,
                                            const char *key) {
    char pat[320];
    int pn = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (pn <= 0 || (size_t)pn >= sizeof(pat))
        return 0;
    const char *p = obj_start;
    while (p < obj_end && (p = strstr(p, pat)) != NULL && p < obj_end) {
        const char *q = p + pn;
        while (q < obj_end && isspace((unsigned char)*q)) q++;
        if (q < obj_end && *q == ':') {
            q++;
            while (q < obj_end && isspace((unsigned char)*q)) q++;
            if (q + 4 <= obj_end && strncmp(q, "true", 4) == 0 &&
                (q + 4 == obj_end || !isalnum((unsigned char)q[4]))) {
                return 1;
            }
            return 0;
        }
        p += pn;
    }
    return 0;
}

/* Check OnionHEN/Vice Machine state/<TITLE_ID>.json for enabled patch toggle:
 * supports both `"eboot.bin|<Name>": true` and `"<Name>": true` inside `"enabled"`. */
static inline int vmch_xml_state_is_enabled(const char *state_json,
                                            const char *app_elf,
                                            const char *patch_name) {
    if (!state_json || !patch_name || !patch_name[0])
        return 0;
    const char *en = strstr(state_json, "\"enabled\"");
    if (!en)
        return 0;
    const char *brace = strchr(en + 9, '{');
    if (!brace)
        return 0;
    const char *end = strchr(brace + 1, '}');
    if (!end)
        return 0;

    if (app_elf && app_elf[0]) {
        char compound[288];
        int cn = snprintf(compound, sizeof(compound), "%s|%s", app_elf, patch_name);
        if (cn > 0 && (size_t)cn < sizeof(compound) &&
            vmch_xml_json_key_is_true(brace, end, compound)) {
            return 1;
        }
    }
    return vmch_xml_json_key_is_true(brace, end, patch_name);
}

static inline int vmch_xml_decode_value(const char *type, const char *val,
                                        uint8_t *out, size_t out_cap, size_t *out_len) {
    if (!val || !out || !out_len || out_cap == 0)
        return 0;
    *out_len = 0;

    if (type && vmch_xml_ieq(type, "utf8")) {
        size_t n = strlen(val);
        if (n == 0 || n > out_cap)
            return 0;
        memcpy(out, val, n);
        *out_len = n;
        return 1;
    }

    if (type && (vmch_xml_ieq(type, "byte") || vmch_xml_ieq(type, "bytes16") ||
                 vmch_xml_ieq(type, "bytes32") || vmch_xml_ieq(type, "bytes64"))) {
        size_t width = 1;
        if (vmch_xml_ieq(type, "bytes16")) width = 2;
        else if (vmch_xml_ieq(type, "bytes32")) width = 4;
        else if (vmch_xml_ieq(type, "bytes64")) width = 8;
        if (width > out_cap)
            return 0;
        char *end = NULL;
        unsigned long long v = strtoull(val, &end, 16);
        if (!end || end == val)
            return 0;
        for (size_t i = 0; i < width; i++)
            out[i] = (uint8_t)((v >> (i * 8u)) & 0xffu);
        *out_len = width;
        return 1;
    }

    /* Default: Type="bytes" (raw byte-order hex string, spaces/0x optional). */
    const char *p = val;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
        p += 2;
    size_t count = 0;
    int hi = -1;
    for (; *p; p++) {
        if (isspace((unsigned char)*p))
            continue;
        int nib = vmch_xml_hex_nibble(*p);
        if (nib < 0)
            return 0;
        if (hi < 0) {
            hi = nib;
        } else {
            if (count >= out_cap)
                return 0;
            out[count++] = (uint8_t)((hi << 4) | nib);
            hi = -1;
        }
    }
    if (hi >= 0 || count == 0)
        return 0;
    *out_len = count;
    return 1;
}

static inline int vmch_xml_appver_matches(const char *xml_ver, const char *content_ver) {
    if (!xml_ver || !xml_ver[0] || vmch_xml_ieq(xml_ver, "mask"))
        return 1;
    if (!content_ver || !content_ver[0])
        return 1;
    return strcmp(xml_ver, content_ver) == 0;
}

static inline int vmch_xml_apply_buffer(const char *xml,
                                        const char *state_json,
                                        const char *content_ver,
                                        vmch_patch_write_fn write_fn,
                                        void *ctx,
                                        VmchXmlPatchStats *out_stats) {
    VmchXmlPatchStats stats = {0, 0, 0};
    if (!xml || !state_json || !write_fn) {
        if (out_stats) *out_stats = stats;
        return -1;
    }

    const char *cur = xml;
    while ((cur = strstr(cur, "<Metadata")) != NULL) {
        const char *tag_end = strchr(cur, '>');
        if (!tag_end)
            break;
        const char *block_end = strstr(tag_end + 1, "</Metadata>");
        if (!block_end)
            break;

        char name[192] = {0};
        char app_ver[32] = {0};
        char app_elf[64] = {0};
        vmch_xml_extract_attr(cur, tag_end, "Name", name, sizeof(name));
        vmch_xml_extract_attr(cur, tag_end, "AppVer", app_ver, sizeof(app_ver));
        vmch_xml_extract_attr(cur, tag_end, "AppElf", app_elf, sizeof(app_elf));

        int elf_ok = (!app_elf[0] || vmch_xml_ieq(app_elf, "eboot.bin"));
        const char *state_elf = app_elf[0] ? app_elf : "eboot.bin";

        if (name[0] && elf_ok && vmch_xml_appver_matches(app_ver, content_ver) &&
            vmch_xml_state_is_enabled(state_json, state_elf, name)) {
            stats.patches_matched++;
            const char *lcur = tag_end + 1;
            while (lcur < block_end && (lcur = strstr(lcur, "<Line")) != NULL && lcur < block_end) {
                const char *lend = strchr(lcur, '>');
                if (!lend || lend > block_end)
                    break;

                char ltype[24] = {0};
                char laddr[32] = {0};
                char lval[4200] = {0};
                vmch_xml_extract_attr(lcur, lend, "Type", ltype, sizeof(ltype));
                int has_addr = vmch_xml_extract_attr(lcur, lend, "Address", laddr, sizeof(laddr));
                int has_val = vmch_xml_extract_attr(lcur, lend, "Value", lval, sizeof(lval));

                if (has_addr && has_val) {
                    char *aend = NULL;
                    unsigned long long addr = strtoull(laddr, &aend, 0);
                    uint8_t bytes[VMCH_XML_MAX_LINE_BYTES];
                    size_t blen = 0;
                    if (aend && aend != laddr &&
                        addr >= VMCH_XML_MIN_ADDR && addr < VMCH_XML_MAX_ADDR &&
                        vmch_xml_decode_value(ltype[0] ? ltype : "bytes", lval,
                                              bytes, sizeof(bytes), &blen)) {
                        if (write_fn(ctx, (uint64_t)addr, bytes, blen) == 0) {
                            stats.lines_applied++;
                        } else {
                            stats.lines_failed++;
                        }
                    } else {
                        stats.lines_failed++;
                    }
                }
                lcur = lend + 1;
            }
        }
        cur = block_end + 11;
    }

    if (out_stats) *out_stats = stats;
    return stats.lines_failed == 0 ? 0 : -1;
}
