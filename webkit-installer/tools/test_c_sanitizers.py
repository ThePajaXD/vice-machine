#!/usr/bin/env python3
"""Host ASan + UBSan unit tests for Vice Machine C parsers, guards, and SHA-256."""

import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "src"
INC_DIR = ROOT / "include"

FETCHER_TEST_C = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void installer_log(const char *fmt, ...) { (void)fmt; }
int sceNetInit(void) { return 0; }
int sceNetPoolCreate(const char *n, int s, int f) { (void)n; (void)s; (void)f; return -1; }
int sceNetPoolDestroy(int id) { (void)id; return 0; }
int sceSslInit(size_t s) { (void)s; return -1; }
int sceSslTerm(int id) { (void)id; return 0; }
int sceHttp2Init(int a, int b, size_t c, int d) { (void)a; (void)b; (void)c; (void)d; return -1; }
int sceHttp2Term(int id) { (void)id; return 0; }
int sceHttp2CreateTemplate(int a, const char *b, int c, int d) { (void)a; (void)b; (void)c; (void)d; return -1; }
int sceHttp2DeleteTemplate(int id) { (void)id; return 0; }
int sceHttp2SetAutoRedirect(int a, int b) { (void)a; (void)b; return 0; }
int sceHttp2SetConnectTimeOut(int a, uint32_t b) { (void)a; (void)b; return 0; }
int sceHttp2SetRecvTimeOut(int a, uint32_t b) { (void)a; (void)b; return 0; }
int sceHttp2SslDisableOption(int a, uint32_t b) { (void)a; (void)b; return 0; }
int sceHttp2CreateRequestWithURL(int a, const char *b, const char *c, uint64_t d) { (void)a; (void)b; (void)c; (void)d; return -1; }
int sceHttp2DeleteRequest(int id) { (void)id; return 0; }
int sceHttp2SendRequest(int a, const void *b, size_t c) { (void)a; (void)b; (void)c; return -1; }
int sceHttp2GetStatusCode(int a, int *b) { (void)a; (void)b; return -1; }
int sceHttp2ReadData(int a, void *b, size_t c) { (void)a; (void)b; (void)c; return -1; }

#include "payload_fetcher.c"

typedef struct {
    int count;
    uint64_t addrs[8];
    size_t lens[8];
    uint8_t first[8];
} MockXmlWrites;

static int mock_xml_write_cb(void *ctx, uint64_t addr, const uint8_t *bytes, size_t len) {
    MockXmlWrites *w = (MockXmlWrites *)ctx;
    if (w->count >= 8) return -1;
    w->addrs[w->count] = addr;
    w->lens[w->count] = len;
    w->first[w->count] = len > 0 ? bytes[0] : 0;
    w->count++;
    return 0;
}

int main(void) {
    /* 1. FIPS 180-4 SHA-256 vectors (empty, short, 56-byte boundary, multi-block) */
    const char *inputs[4] = {
        "",
        "abc",
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
        "The quick brown fox jumps over the lazy dog"
    };
    const char *expected[4] = {
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
        "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"
    };
    for (int i = 0; i < 4; i++) {
        VmchSha256 ctx;
        char hex[65];
        sha256_init(&ctx);
        sha256_update(&ctx, (const uint8_t *)inputs[i], strlen(inputs[i]));
        sha256_final_hex(&ctx, hex);
        assert(is_valid_sha256_hex(hex));
        assert(strcmp(hex, expected[i]) == 0);
    }
    assert(!is_valid_sha256_hex(""));
    assert(!is_valid_sha256_hex("deadbeef"));
    assert(!is_valid_sha256_hex("g000000000000000000000000000000000000000000000000000000000000000"));

    /* 2. Safe filename & stem matching (incl. wheelpad & backup rejection) */
    assert(is_safe_name_local("wheelpad.elf"));
    assert(!is_safe_name_local("../evil.elf"));
    assert(!is_safe_name_local("a/b.elf"));
    assert(stem_matches_local("wheelpad.elf", "wheelpad-ffb.elf"));
    assert(stem_matches_local("VI.QSSR.elf", "VI.QSSR-b12.elf"));
    assert(stem_matches_local("leonida-ee.elf", "leonida-ee-v3.4.0.elf"));
    assert(stem_matches_local("klogsrv.elf", "klogsrv-ps5.elf"));
    assert(stem_matches_local("kstuff.elf", "kstuff-14xx.elf"));
    assert(stem_matches_local("ps5-vicefx.elf", "vicefx_1.1.2.elf"));
    assert(!stem_matches_local("ps5-vicefx.elf", "ps5-vicefx-1.1.2.orig.elf"));
    assert(!stem_matches_local("ps5-vicefx.elf", "ps5-vicefx.bak.elf"));

    /* 3. JSON field parser resists keys inside string values & escaped quotes */
    const char *obj = "{\"note\":\"mentions \\\"url\\\" here\",\"name\":\"wheelpad.elf\",\"url\":\"https://example.com/a.elf\",\"sha256\":\"15fe3cf9abc001800f4cdfdc81949c99755741b1ff8829f580fba1219eedb8ce\"}";
    char out[128];
    assert(parse_json_field_in_range(obj, obj + strlen(obj), "url", out, sizeof(out)));
    assert(strcmp(out, "https://example.com/a.elf") == 0);
    assert(parse_json_field_in_range(obj, obj + strlen(obj), "sha256", out, sizeof(out)));
    assert(is_valid_sha256_hex(out));

    printf("PASS payload_fetcher ASan+UBSan unit tests\n");
    return 0;
}
"""

RUNNER_TEST_C = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define main vmch_runner_main
#include "vice_runner.c"
#undef main

static uint8_t g_mock_kprocs[2 * 512];
static int g_mock_sysctl_enomem_once = 0;

static void init_mock_kprocs(void) {
    memset(g_mock_kprocs, 0, sizeof(g_mock_kprocs));
    int sz = 512;
    pid_t p1 = 4242, p2 = 4243;
    memcpy(g_mock_kprocs, &sz, sizeof(sz));
    memcpy(g_mock_kprocs + 72, &p1, sizeof(p1));
    memcpy(g_mock_kprocs + 447, "ftpsrv.elf", 10);
    memcpy(g_mock_kprocs + 512, &sz, sizeof(sz));
    memcpy(g_mock_kprocs + 512 + 72, &p2, sizeof(p2));
    memcpy(g_mock_kprocs + 512 + 447, "wheelpad-ffb", 12);
}

int sysctl(const int *a, unsigned int b, void *c, size_t *d, const void *e, size_t f) {
    (void)a; (void)b; (void)e; (void)f;
    if (!d) return -1;
    if (c == NULL) {
        *d = sizeof(g_mock_kprocs);
        return 0;
    }
    if (g_mock_sysctl_enomem_once) {
        g_mock_sysctl_enomem_once = 0;
        errno = ENOMEM;
        return -1;
    }
    if (*d < sizeof(g_mock_kprocs)) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(c, g_mock_kprocs, sizeof(g_mock_kprocs));
    *d = sizeof(g_mock_kprocs);
    return 0;
}
intptr_t kernel_dynlib_dlsym(int pid, uint32_t handle, const char *sym) { (void)pid; (void)handle; (void)sym; return 0; }
uint32_t kernel_get_fw_version(void) { return 0x13600007u; }
uint64_t kernel_get_ucred_authid(pid_t pid) { (void)pid; return 0; }
int32_t kernel_set_ucred_authid(pid_t pid, uint64_t authid) { (void)pid; (void)authid; return 0; }
int32_t kernel_set_ucred_caps(pid_t pid, const uint8_t caps[16]) { (void)pid; (void)caps; return 0; }
static int g_kcopyin_calls = 0;
static size_t g_kcopyin_total = 0;
int kernel_proc_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len) {
    (void)pid; (void)buf;
    /* Assert every call stays strictly within a single 4 KiB page. */
    assert(((size_t)(addr & 0xfff) + len) <= 0x1000u);
    g_kcopyin_calls++;
    g_kcopyin_total += len;
    return 0;
}
static int g_mdbg_mode = 0; /* 0=fail, 1=locked(noop), 2=zeros, 3=code */
int mdbg_copyout(pid_t pid, intptr_t addr, void *buf, size_t len) {
    (void)pid; (void)addr;
    if (g_mdbg_mode == 0) return -1;
    if (g_mdbg_mode == 1) return 0; /* simulate FW >=14.00 locked execute-only noop */
    if (g_mdbg_mode == 2) { memset(buf, 0, len); return 0; }
    static const uint8_t code[16] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x50, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    memcpy(buf, code, len < sizeof(code) ? len : sizeof(code));
    return 0;
}
int mdbg_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len) { (void)pid; (void)buf; (void)addr; (void)len; return -1; }
int sceKernelGetAppInfo(pid_t pid, void *info) {
    if (pid == 4242 && info) {
        memcpy((uint8_t *)info + 12, "PPSA38500", 9);
        return 0;
    }
    return -1;
}
int sceKernelOpenEventFlag(vmch_evflag_t *ef, const char *name) { (void)name; if (ef) *ef = -1; return -1; }
int sceKernelPollEventFlag(vmch_evflag_t ef, uint64_t a, unsigned int b, uint64_t *r) { (void)ef; (void)a; (void)b; if (r) *r = 0; return -1; }
int sceKernelCloseEventFlag(vmch_evflag_t ef) { (void)ef; return 0; }
static int g_notify_calls = 0;
int sceKernelSendNotificationRequest(int a, notify_request_t *b, size_t c, int d) { (void)a; (void)b; (void)c; (void)d; g_notify_calls++; return 0; }
int sceKernelLoadStartModule(const char *a, size_t b, const void *c, uint32_t d, const void *e, int *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return -1; }
int sceUserServiceInitialize(void *a) { (void)a; return 0; }
int sceUserServiceGetForegroundUser(int *a) { (void)a; return -1; }
int sceUserServiceGetInitialUser(int *a) { (void)a; return -1; }
int sceLncUtilInitialize(void) { return 0; }
int sceLncUtilTerminate(void) { return 0; }
uint32_t sceLncUtilLaunchApp(const char *a, const char *b[], LncAppParam *c) { (void)a; (void)b; (void)c; return 0; }
int sceLncUtilGetAppIdOfRunningBigApp(void) { return -1; }
int sceSystemServiceGetAppIdOfRunningBigApp(void) { return -1; }
int sceSystemServiceKillApp(int a, int b, int c, int d) { (void)a; (void)b; (void)c; (void)d; return 0; }

typedef struct {
    int count;
    uint64_t addrs[8];
    size_t lens[8];
    uint8_t first[8];
} MockXmlWrites;

static int mock_xml_write_cb(void *ctx, uint64_t addr, const uint8_t *bytes, size_t len) {
    MockXmlWrites *w = (MockXmlWrites *)ctx;
    if (w->count >= 8) return -1;
    w->addrs[w->count] = addr;
    w->lens[w->count] = len;
    w->first[w->count] = len > 0 ? bytes[0] : 0;
    w->count++;
    return 0;
}

int main(void) {
    /* 1. Firmware BCD decoding & @if-fw directive parser */
    assert(get_fw_decimal() == 1360);
    int match = 0;
    char elf[64] = {0};
    assert(parse_if_fw_directive("# @if-fw <=13.60 kstuff.elf", 1360, &match, elf, sizeof(elf)));
    assert(match == 1 && strcmp(elf, "kstuff.elf") == 0);
    assert(parse_if_fw_directive("# @if-fw >=14.00 kstuff-14xx.elf", 1360, &match, elf, sizeof(elf)));
    assert(match == 0 && elf[0] == '\0');
    assert(parse_if_fw_directive("# @if-fw >=14.00 kstuff-14xx.elf", 1442, &match, elf, sizeof(elf)));
    assert(match == 1 && strcmp(elf, "kstuff-14xx.elf") == 0);

    /* 2. kstuff/HEN classification & strict path whitelist */
    assert(is_kstuff_name("kstuff.elf"));
    assert(is_kstuff_name("kstuff-14xx.elf"));
    assert(is_kstuff_name("KSTUFF_ng.ELF"));
    assert(!is_kstuff_name("kstuff.txt"));
    assert(is_hen_elf("OnionHEN.elf"));
    assert(is_hen_elf("onionHEN_v1.1.0.elf"));
    assert(is_safe_flag_path("/data/viceFx/ps5-fg-gens0"));
    assert(is_safe_flag_path("/data/vicetuner/flag"));
    assert(is_safe_flag_path("/data/vice_machine/ok"));
    assert(!is_safe_flag_path("/data/ps5_autoloader/autoload.txt"));
    assert(!is_safe_flag_path("/data/viceFx/../ps5_autoloader"));
    assert(!is_safe_flag_path("/data/viceFx/sub/nested"));
    assert(is_safe_title_id("PPSA38500"));
    assert(!is_safe_title_id("../bad"));

    /* 3. ViceFX status token & KV parser */
    assert(has_vfx_v1_token("v=1 fg=0 base=4450 ups=fsr4"));
    assert(!has_vfx_v1_token("rev=1 fg=0 base=4450"));
    int base_val = 0;
    char ups[24] = {0};
    assert(parse_vfx_status_kv("v=1 fg=0 base=4450 out=4450 ups=fsr4 rin=1920x1080", &base_val, ups, sizeof(ups)));
    assert(base_val == 4450 && strcmp(ups, "fsr4") == 0);

    /* 4. Hardened JSON helpers */
    const char *cfg = "{\"note\":\"ignore \\\"fan_target_c\\\" in text\",\"default_profile\":\"01_vicefx_fsr4_lite.txt\",\"fan_target_c\":70,\"neg\":-5,\"skip_hen\":false}";
    char s[64] = {0};
    assert(extract_json_string(cfg, "default_profile", s, sizeof(s)) && strcmp(s, "01_vicefx_fsr4_lite.txt") == 0);
    assert(extract_json_int(cfg, "fan_target_c", 0) == 70);
    assert(extract_json_int(cfg, "neg", 0) == -5);
    assert(extract_json_bool(cfg, "skip_hen", 1) == 0);

    /* 5. vmch_proc.h KERN_PROC_ALL lookup + ENOMEM retry path (alignment-safe) */
    init_mock_kprocs();
    g_mock_sysctl_enomem_once = 1;
    assert(vmch_proc_find_exact("ftpsrv.elf") == 4242);
    char matched[16] = {0};
    assert(has_active_session_process(matched, sizeof(matched)));
    assert(strcmp(matched, "ftpsrv.elf") == 0);
    const char *wp[1] = { "wheelpad" };
    assert(vmch_proc_find_any_substr(wp, 1, matched, sizeof(matched)));
    assert(strcmp(matched, "wheelpad-ffb") == 0);

    /* 6. Native one-shot XML game patcher (vmch_xml_patch.h) */
    const char *state_json =
        "{\"version\":1,\"title_id\":\"PPSA38500\",\"enabled\":{"
        "\"eboot.bin|Gore &amp; Limbs\":false,"
        "\"eboot.bin|Gore & Limbs\":true,"
        "\"eboot.bin|Skip intro logos\":true,"
        "\"eboot.bin|Disabled Patch\":false,"
        "\"eboot.bin|Future Build\":true}}";
    const char *xml =
        "<Patch><TitleID><ID>PPSA38500</ID></TitleID>"
        "<Metadata Name=\"Gore &amp; Limbs\" AppVer=\"01.002.001\" AppElf=\"eboot.bin\">"
        "<PatchList>"
        "<Line Type=\"bytes\" Address=\"0x0643702e\" Value=\"ffffff7f\"/>"
        "<Line Type=\"byte\" Address=\"0x0617a657\" Value=\"eb\"/>"
        "</PatchList></Metadata>"
        "<Metadata Name=\"Skip intro logos\" AppVer=\"01.002.001\" AppElf=\"eboot.bin\">"
        "<PatchList>"
        "<Line Type=\"bytes\" Address=\"0x04877f43\" Value=\"c7470801000000eb0f\"/>"
        "</PatchList></Metadata>"
        "<Metadata Name=\"Disabled Patch\" AppVer=\"01.002.001\" AppElf=\"eboot.bin\">"
        "<PatchList><Line Type=\"bytes\" Address=\"0x00500000\" Value=\"9090\"/></PatchList></Metadata>"
        "<Metadata Name=\"Future Build\" AppVer=\"01.003.001\" AppElf=\"eboot.bin\">"
        "<PatchList><Line Type=\"bytes\" Address=\"0x00500010\" Value=\"9090\"/></PatchList></Metadata>"
        "</Patch>";
    MockXmlWrites mw;
    memset(&mw, 0, sizeof(mw));
    VmchXmlPatchStats xst;
    assert(vmch_xml_apply_buffer(xml, state_json, "01.002.001", mock_xml_write_cb, &mw, &xst) == 0);
    assert(xst.patches_matched == 2 && xst.lines_applied == 3 && xst.lines_failed == 0);
    assert(mw.count == 3);
    assert(mw.addrs[0] == 0x0643702eULL && mw.lens[0] == 4 && mw.first[0] == 0xff);
    assert(mw.addrs[1] == 0x0617a657ULL && mw.lens[1] == 1 && mw.first[1] == 0xeb);
    assert(mw.addrs[2] == 0x04877f43ULL && mw.lens[2] == 9 && mw.first[2] == 0xc7);

    /* Reject out-of-range low address (< 0x400000) */
    const char *bad_xml =
        "<Patch><Metadata Name=\"Skip intro logos\" AppVer=\"01.002.001\" AppElf=\"eboot.bin\">"
        "<Line Type=\"bytes\" Address=\"0x00001000\" Value=\"90\"/></Metadata></Patch>";
    memset(&mw, 0, sizeof(mw));
    assert(vmch_xml_apply_buffer(bad_xml, state_json, "01.002.001", mock_xml_write_cb, &mw, &xst) != 0);
    assert(mw.count == 0 && xst.lines_failed == 1);

    /* 7. quiet_notify suppresses info popups while preserving critical error popups */
    g_notify_calls = 0;
    g_quiet_notify = 1;
    vmch_notify("silent info");
    assert(g_notify_calls == 0);
    vmch_notify_err("critical error");
    assert(g_notify_calls == 1);
    g_quiet_notify = 0;
    vmch_notify("normal info");
    assert(g_notify_calls == 2);

    /* 8. eboot.bin .text double-fill sentinel & TitleID process lookup */
    assert(find_game_pid_by_title("PPSA38500") == 4242);
    assert(find_game_pid_by_title("PPSA99999") == -1);
    g_mdbg_mode = 0; assert(!is_eboot_text_ready(4242));
    g_mdbg_mode = 1; assert(!is_eboot_text_ready(4242));
    g_mdbg_mode = 2; assert(!is_eboot_text_ready(4242));
    g_mdbg_mode = 3; assert(is_eboot_text_ready(4242));

    /* 9. 4 KiB page-split kernel_proc_copyin (guards against PS5 SDK v0.50 cross-page bug) */
    uint8_t cross_buf[32];
    memset(cross_buf, 0x90, sizeof(cross_buf));
    g_kcopyin_calls = 0;
    g_kcopyin_total = 0;
    assert(ps5_proc_copyin_pages(4242, 0x00400ff0ULL, cross_buf, sizeof(cross_buf)) == 0);
    assert(g_kcopyin_calls == 2 && g_kcopyin_total == sizeof(cross_buf));

    /* 10. sanitize_leonida_settings_for_qssr clears conflicting Leonida keys atomically */
    char le_tmp[] = "/tmp/vmch_le_test_XXXXXX";
    int le_fd = mkstemp(le_tmp);
    assert(le_fd >= 0);
    const char *le_dirty =
        "# Leonida\r\n"
        "60 FPS=1\r\n"
        "1080p=1\r\n"
        "720p=on\r\n"
        "No Motion Blur=1\r\n"
        "PS5 preset on PS5 Pro with PSSR=1\r\n"
        "PSSR auto exposure=0\r\n";
    assert(write(le_fd, le_dirty, strlen(le_dirty)) == (ssize_t)strlen(le_dirty));
    close(le_fd);
    assert(sanitize_leonida_settings_for_qssr(le_tmp) == 3);
    assert(sanitize_leonida_settings_for_qssr(le_tmp) == 0);
    char *le_clean = read_text_file_alloc(le_tmp, 4096);
    assert(le_clean != NULL);
    assert(strstr(le_clean, "60 FPS=1\r\n") != NULL);
    assert(strstr(le_clean, "1080p=0\r\n") != NULL);
    assert(strstr(le_clean, "720p=0\r\n") != NULL);
    assert(strstr(le_clean, "No Motion Blur=1\r\n") != NULL);
    assert(strstr(le_clean, "PS5 preset on PS5 Pro with PSSR=0\r\n") != NULL);
    assert(strstr(le_clean, "PSSR auto exposure=0\r\n") != NULL);
    free(le_clean);
    unlink(le_tmp);

    /* 11. QSSR 3D gfx trim pointer & struct sanity guards */
    assert(is_valid_user_ptr64(0x0000000200400000ULL));
    assert(!is_valid_user_ptr64(0ULL));
    assert(!is_valid_user_ptr64(0x0000000200400004ULL));
    assert(!is_valid_user_ptr64(0xffff800000000000ULL));
    assert(is_valid_qssr_gfx_struct(1, 2, 1, 1, 2));
    assert(!is_valid_qssr_gfx_struct(2, 0, 0, 0, 2));
    assert(!is_valid_qssr_gfx_struct(1, 6, 0, 0, 2));
    assert(!is_valid_qssr_gfx_struct(1, 0, 0, 0, 0));

    /* 12. Automatic shutdown/reboot event-flag detector & daemon exclusion filter */
    assert(!is_full_shutdown_requested(0x1000003e8ULL, 0x4080004ULL)); /* WORKING w/ high counter bit */
    assert(!is_full_shutdown_requested(1000ULL, 0ULL));                /* WORKING */
    assert(!is_full_shutdown_requested(300ULL, 0x400ULL));             /* Rest Mode */
    assert(!is_full_shutdown_requested(500ULL, 0x200000ULL));          /* ShellUI standby bit */
    assert(is_full_shutdown_requested(0x100000064ULL, 0x4080004ULL));  /* FW 13.60 SHUTDOWN_ON_GOING */
    assert(is_full_shutdown_requested(100ULL, 0ULL));                  /* SHUTDOWN_ON_GOING */
    assert(is_full_shutdown_requested(1000ULL, 0x100ULL));             /* TURN_OFF_REQUEST */
    assert(is_full_shutdown_requested(1000ULL, 0x200ULL));             /* REBOOT_REQUEST */
    static const char *const q_needles[] = { "ftpsrv", "wheelpad" };
    static const char *const q_excludes[] = { "wheelpad" };
    pid_t q_pids[4] = {0};
    size_t q_cnt = vmch_proc_collect_matching(q_needles, 2, q_excludes, 1, q_pids, 4);
    assert(q_cnt == 1 && q_pids[0] == 4242);

    printf("PASS vice_runner ASan+UBSan unit tests\n");
    return 0;
}
"""


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        (tmp_path / "sys").mkdir()
        (tmp_path / "ps5").mkdir()
        (tmp_path / "installer_support.h").write_text(
            "#pragma once\ntypedef struct { char message[1024]; } notify_request_t;\n"
            "void installer_log(const char *fmt, ...);\n",
            encoding="utf-8",
        )
        (tmp_path / "vicemachine_version.h").write_text(
            '#pragma once\n#define VMCH_FULL_VERSION "0.7.1"\n#define VMCH_BUILD_TIME "test"\n',
            encoding="utf-8",
        )
        (tmp_path / "sys" / "sysctl.h").write_text(
            "#pragma once\n#include <stddef.h>\n"
            "int sysctl(const int *, unsigned int, void *, size_t *, const void *, size_t);\n",
            encoding="utf-8",
        )
        (tmp_path / "ps5" / "kernel.h").write_text(
            "#pragma once\n#include <stddef.h>\n#include <stdint.h>\n#include <unistd.h>\n"
            "intptr_t kernel_dynlib_dlsym(int, uint32_t, const char *);\n"
            "uint32_t kernel_get_fw_version(void);\n"
            "uint64_t kernel_get_ucred_authid(pid_t);\n"
            "int32_t kernel_set_ucred_authid(pid_t, uint64_t);\n"
            "int32_t kernel_set_ucred_caps(pid_t, const uint8_t[16]);\n"
            "int kernel_proc_copyin(pid_t, const void *, intptr_t, size_t);\n",
            encoding="utf-8",
        )
        (tmp_path / "ps5" / "mdbg.h").write_text(
            "#pragma once\n#include <stddef.h>\n#include <stdint.h>\n#include <unistd.h>\n"
            "int mdbg_copyout(pid_t, intptr_t, void *, size_t);\n"
            "int mdbg_copyin(pid_t, const void *, intptr_t, size_t);\n",
            encoding="utf-8",
        )

        cc_flags = [
            "cc", "-O1", "-g", "-fno-omit-frame-pointer",
            "-fsanitize=address,undefined",
            "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
            f"-I{INC_DIR}", f"-I{SRC_DIR}", f"-I{tmp_path}",
        ]

        for name, code in (("test_fetcher", FETCHER_TEST_C), ("test_runner", RUNNER_TEST_C)):
            c_file = tmp_path / f"{name}.c"
            bin_file = tmp_path / name
            c_file.write_text(code, encoding="utf-8")
            subprocess.check_call(cc_flags + [str(c_file), "-o", str(bin_file)])
            subprocess.check_call([str(bin_file)])

    print("All Vice Machine C ASan+UBSan tests passed!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
