#!/usr/bin/env python3
"""Smoke tests for Vice Machine WebKit Installer (VMCH00001) isolation & build."""

import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO_ROOT = os.path.dirname(ROOT)


def assert_contains(path, needle):
    text = open(path, encoding="utf-8").read()
    assert needle in text, f"Expected {needle!r} in {path}"


def assert_not_contains(path, needle):
    text = open(path, encoding="utf-8").read()
    assert needle not in text, f"Unexpected {needle!r} in {path}"


def main():
    # 1. param.json.template isolation checks
    param = json.loads(
        open(os.path.join(ROOT, "assets", "param.json.template"), encoding="utf-8").read()
    )
    assert param["titleId"] == "VMCH00001"
    assert param["applicationCategoryType"] == 65536
    assert param["deeplinkUri"] == "http://127.0.0.1:18184/app/index.html"
    for lang in ("en-US", "es-419", "es-ES"):
        assert param["localizedParameters"][lang]["titleName"] == "Vice Machine"

    # 2. C header & HTTP server isolation checks
    version_txt = open(os.path.join(ROOT, "VERSION"), encoding="utf-8").read().strip()
    hdr = os.path.join(ROOT, "include", "vicemachine.h")
    assert_contains(hdr, f'#define VMCH_VERSION "{version_txt}"')
    assert_contains(hdr, "#define VMCH_PORT 18184")
    assert_contains(hdr, '#define VMCH_TITLE_ID "VMCH00001"')
    assert_contains(hdr, '#define VMCH_DATA_DIR "/data/vice_machine"')
    assert_contains(hdr, '#define VMCH_THREAD_NAME "vicemachine.elf"')
    assert_contains(hdr, "#define VMCH_MAX_CACHE_FW")

    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "confirm=all-webkit-apps")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "apply_custom_icon_if_present")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "bootstrap_vice_machine_data_dir")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "ROUTE_SYNC_PAYLOADS")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "ps5-fg-game-graphics.txt")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "lfc-takeover")
    assert_contains(os.path.join(ROOT, "src", "payload_fetcher.c"), "payload_fetcher_sync_missing")
    assert_contains(os.path.join(ROOT, "src", "payload_fetcher.c"), "sceHttp2SendRequest")
    assert_not_contains(os.path.join(ROOT, "src", "payload_fetcher.c"), "/data/ps5_autoloader")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "active_log_waiters")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "VMCH_MAX_CACHE_FW")
    assert_not_contains(os.path.join(ROOT, "src", "main.c"), "/data/ps5_autoloader")
    assert_not_contains(os.path.join(ROOT, "src", "http_server.c"), "/data/ps5_autoloader")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_PROFILE_SLOT:")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_STREAM_CHUNK")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "last_run.log")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "SHUT_WR")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_DRAIN_TIMEOUT_MS 40")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_ACTION_LOG_PATH")
    assert_contains(os.path.join(ROOT, "src", "http_server.c"), "brand-icon.png")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "kstuff_sent")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "is_kstuff_name")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "has_vfx_v1_token")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_VFX_OK_PATH")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_PS5DEBUG_PORT")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "preflight_check_profile")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "resolve_payload_path")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_PLDMGR_PAYLOADS_DIR")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "VMCH_FAN_SET_AUTOSERVO")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "start_fan_watchdog")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "parse_if_fw_directive")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "get_fw_decimal")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "resolve_leonida_elf")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "ACTION:RESTART_GAME")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "ACTION:PLDMGR")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "dev_mode")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "sceSystemServiceKillApp")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@leonida")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "sceLncUtilLaunchApp")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "dismiss_webkit_to_home")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "pshomeui:navigateToHome")
    assert_contains(os.path.join(ROOT, "src", "main.c"), "dismiss_installer_browser_to_home")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "has_active_session_process")
    assert_contains(os.path.join(ROOT, "include", "vmch_proc.h"), "vmch_proc_find_any_substr")
    assert_contains(os.path.join(ROOT, "tools", "gen_icons.py"), "BRAND_PNG_PATH")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "patchRunnerSlot")
    assert_contains(os.path.join(ROOT, "payloads/autoloader.js"), "fetchPatchedRunner")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@no-auto-launch")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@mkdir")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@rmdir")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@launch-now")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@wait-vicefx")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "@launch")
    assert_not_contains(os.path.join(ROOT, "src", "vice_runner.c"), "/data/ps5_autoloader")
    assert_not_contains(os.path.join(ROOT, "src", "vice_runner.c"), "/tmp/")

    # 3. Frontend checks (pointer, installer, host, launcher)
    for rel in (
        "frontend/pointer/index.html",
        "frontend/installer/index.html",
        "frontend/installer/installer.js",
        "frontend/host/index.html",
        "frontend/host/app.js",
        "frontend/launcher/index.html",
        "frontend/launcher/app.js",
    ):
        fpath = os.path.join(ROOT, rel)
        assert os.path.isfile(fpath), f"Missing {fpath}"
        assert_not_contains(fpath, "/data/ps5_autoloader")

    assert_contains(os.path.join(ROOT, "frontend/installer/installer.js"), "confirm=all-webkit-apps")
    assert_contains(os.path.join(ROOT, "frontend/installer/installer.js"), "/sync-payloads")
    assert_contains(os.path.join(ROOT, "frontend/launcher/index.html"), "PPSA38500")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "enterWarmBootGuard")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "stopGamepad")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "axisDir")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "ACTION:LEONIDA")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "ACTION:LAUNCH_GAME")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "ACTION:RESTART_GAME")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "ACTION:PLDMGR")
    assert_contains(os.path.join(ROOT, "payloads/autoloader.js"), "ACTION:LEONIDA")
    assert_contains(os.path.join(ROOT, "payloads/autoloader.js"), "ACTION:LAUNCH_GAME")
    assert_contains(os.path.join(ROOT, "payloads/autoloader.js"), "ACTION:RESTART_GAME")
    assert_contains(os.path.join(ROOT, "payloads/autoloader.js"), "ACTION:PLDMGR")
    assert_contains(os.path.join(ROOT, "payloads/autoloader.js"), "enterWarmBootGuard")
    assert_not_contains(os.path.join(ROOT, "payloads/autoloader.js"), "/data/ps5_autoloader")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "01_vicefx_fsr4_lite.txt")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "04_orbis_clean.txt")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "05_fsr4_g29_wheel.txt")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "06_qssr_experimental.txt")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "@leonida")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "profile-tile")
    assert_not_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "/brand-icon.png")
    assert_contains(os.path.join(ROOT, "frontend/pointer/index.html"), "[[MAX_FW_PLACEHOLDER]]")
    assert_contains(os.path.join(ROOT, "frontend/installer/installer.js"), "[[MAX_FW_PLACEHOLDER]]")

    # 4. Profile templates checks (FW 13.60 verified safe delays !5000 / !7000 + full Orbis OS parity)
    profiles_dir = os.path.join(REPO_ROOT, "profiles")
    cfg = json.loads(open(os.path.join(profiles_dir, "config.json"), encoding="utf-8").read())
    assert cfg["default_profile"] == "01_vicefx_fsr4_lite.txt"
    assert cfg["countdown_sec"] == 2
    assert cfg["auto_launch_delay_sec"] == 0
    assert cfg["auto_launch_title"] == "PPSA38500"
    assert cfg["leonida_elf"] == "LeonidaLoader_v0.8.elf"
    assert cfg["fan_target_c"] == 70
    assert cfg["skip_hen"] is False
    assert cfg["quiet_notify"] is False
    assert cfg["dev_mode"] is False
    assert cfg["data_dir"] == "/data/vice_machine"
    assert os.path.isfile(os.path.join(profiles_dir, "defaults", "ps5-fg-game-graphics.txt"))
    assert os.path.isfile(os.path.join(profiles_dir, "defaults", "qssr-settings.txt"))
    sources = json.loads(open(os.path.join(profiles_dir, "defaults", "payload_sources.json"), encoding="utf-8").read())
    fetcher_src = open(os.path.join(ROOT, "src", "payload_fetcher.c"), encoding="utf-8").read()
    assert len(sources["payloads"]) >= 6
    for src in sources["payloads"]:
        assert src["url"].startswith("https://"), f"Non-HTTPS URL: {src}"
        sha = src.get("sha256", "")
        assert len(sha) == 64 and all(c in "0123456789abcdef" for c in sha.lower()), f"Missing/invalid sha256: {src}"
        assert src["url"] in fetcher_src, f"payload_fetcher.c out of sync for URL {src['url']}"
        assert sha in fetcher_src, f"payload_fetcher.c out of sync for sha256 of {src['name']}"
    assert_contains(os.path.join(ROOT, "src", "payload_fetcher.c"), "sha256_final_hex")
    assert_contains(os.path.join(ROOT, "src", "payload_fetcher.c"), '"wheelpad"')
    assert_contains(os.path.join(ROOT, "include", "vmch_proc.h"), "ENOMEM")
    assert_contains(os.path.join(ROOT, "include", "vmch_xml_patch.h"), "vmch_xml_apply_buffer")
    assert_contains(os.path.join(ROOT, "src", "vice_runner.c"), "apply_native_xml_patches_if_needed")
    assert_contains(os.path.join(ROOT, "frontend/launcher/app.js"), "visibilitychange")

    for pname in (
        "01_vicefx_fsr4_lite.txt",
        "02_vicetuner_40fps.txt",
        "03_vicefx_leonida.txt",
        "04_orbis_clean.txt",
        "05_fsr4_g29_wheel.txt",
        "06_qssr_experimental.txt",
    ):
        ppath = os.path.join(profiles_dir, pname)
        assert_contains(ppath, "!5000")
        assert_contains(ppath, "!7000")
        assert_contains(ppath, "vrr-on.elf")

    # Lean gaming profiles omit unused ps5debug-NG / pldmgr daemons (kept on 04 Orbis OS, and ps5debug on 03 Leonida)
    for pname in ("01_vicefx_fsr4_lite.txt", "02_vicetuner_40fps.txt", "05_fsr4_g29_wheel.txt", "06_qssr_experimental.txt"):
        ppath = os.path.join(profiles_dir, pname)
        assert_not_contains(ppath, "ps5debug-NG.elf")
        assert_not_contains(ppath, "pldmgr.elf")
    # Profile 06 QSSR must never load ViceFX/ViceTuner (0x8F6B000 code-cave collision)
    p06 = os.path.join(profiles_dir, "06_qssr_experimental.txt")
    assert_contains(p06, "leonida-ee.elf")
    assert_contains(p06, "VI.QSSR.elf")
    assert_not_contains(p06, "ps5-vicefx.elf")
    assert_not_contains(p06, "vicetuner.elf")
    assert_not_contains(os.path.join(profiles_dir, "03_vicefx_leonida.txt"), "pldmgr.elf")
    assert_contains(os.path.join(profiles_dir, "03_vicefx_leonida.txt"), "ps5debug-NG.elf")
    assert_not_contains(os.path.join(profiles_dir, "04_orbis_clean.txt"), "ps5debug-NG.elf")
    assert_contains(os.path.join(profiles_dir, "04_orbis_clean.txt"), "pldmgr.elf")

    # Enforce identical ViceFX Lite @mkdir/@rmdir directive sets across profiles 01, 03, 05
    def vfx_flag_lines(name):
        return [
            ln.strip()
            for ln in open(os.path.join(profiles_dir, name), encoding="utf-8")
            if ln.strip().startswith(("# @mkdir /data/viceFx/", "# @rmdir /data/viceFx/"))
        ]

    base_flags = vfx_flag_lines("01_vicefx_fsr4_lite.txt")
    assert "# @rmdir /data/viceFx/ps5-fg-upscaler-fsr4full" in base_flags
    assert "# @rmdir /data/viceFx/ps5-fg-color-subtle" in base_flags
    assert vfx_flag_lines("03_vicefx_leonida.txt") == base_flags, "Profile 03 ViceFX flags drifted from 01"
    assert vfx_flag_lines("05_fsr4_g29_wheel.txt") == base_flags, "Profile 05 ViceFX flags drifted from 01"

    assert_contains(os.path.join(profiles_dir, "03_vicefx_leonida.txt"), "@leonida")
    assert_contains(os.path.join(profiles_dir, "04_orbis_clean.txt"), "@no-auto-launch")
    assert_contains(os.path.join(profiles_dir, "05_fsr4_g29_wheel.txt"), "wheelpad.elf")

    # 5. Verify staged AppCache manifest if registry was built
    manifest = os.path.join(ROOT, "frontend", "dist", "cache.appcache")
    if os.path.isfile(manifest):
        assert_contains(manifest, "CACHE MANIFEST")
        assert_contains(manifest, "VMCH00001 :18184")
        assert_contains(manifest, "/app/index.html")
        assert_contains(manifest, "/__complete__")
        assert_not_contains(manifest, "/data/ps5_autoloader")

    print("All Vice Machine WebKit build checks passed!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
