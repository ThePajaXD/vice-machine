#!/usr/bin/env python3
"""Unit tests for tools/vice-sync (offline mock FTP, SHA-256, backup/rollback, presets)."""

import importlib.machinery
import importlib.util
import json
import os
from pathlib import Path
import tempfile

REPO_ROOT = Path(__file__).resolve().parent.parent
VICE_SYNC_PATH = REPO_ROOT / "tools" / "vice-sync"

loader = importlib.machinery.SourceFileLoader("vice_sync", str(VICE_SYNC_PATH))
spec = importlib.util.spec_from_loader(loader.name, loader)
vice_sync = importlib.util.module_from_spec(spec)
loader.exec_module(vice_sync)


class MockFtpClient:
    def __init__(self, initial_files=None):
        self.files = dict(initial_files or {})
        self.dirs = set()

    def ensure_dir(self, remote_dir):
        vice_sync.ensure_safe_remote_path(remote_dir)
        self.dirs.add(remote_dir)

    def remove_dir(self, remote_dir):
        vice_sync.ensure_safe_remote_path(remote_dir)
        self.dirs.discard(remote_dir)

    def list_dir(self, remote_dir):
        prefix = remote_dir.rstrip("/") + "/"
        names = set()
        for path in self.files:
            if path.startswith(prefix):
                rest = path[len(prefix):]
                if "/" not in rest:
                    names.add(rest)
        return sorted(names)

    def list_subdirs(self, remote_dir):
        prefix = remote_dir.rstrip("/") + "/"
        names = set()
        for d in self.dirs:
            if d.startswith(prefix):
                rest = d[len(prefix):]
                if "/" not in rest and rest:
                    names.add(rest)
        return sorted(names)

    def read_file(self, remote_path):
        return self.files.get(remote_path)

    def file_exists(self, remote_path):
        return remote_path in self.files

    def write_file(self, remote_path, data, verify_sha256=False):
        vice_sync.ensure_safe_remote_path(remote_path)
        self.files[remote_path] = data
        if verify_sha256 and self.files.get(remote_path) != data:
            raise IOError("verify failed")


def make_dummy_elf(tag: bytes) -> bytes:
    return b"\x7fELF\x02\x01\x01" + b"\x00" * 57 + tag


def test_isolation_guard():
    try:
        vice_sync.ensure_safe_remote_path("/data/ps5_autoloader/autoload.txt")
        raise AssertionError("Expected forbidden path rejection")
    except ValueError:
        pass


def test_sync_preserves_existing_and_verifies_sha256():
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        payloads_dir = tmp_path / "payloads"
        payloads_dir.mkdir()
        elf_data = make_dummy_elf(b"vicefx-test")
        (payloads_dir / "ps5-vicefx.elf").write_bytes(elf_data)

        manifest_path = tmp_path / "manifest.json"
        vice_sync.generate_manifest(payloads_dir, manifest_path)

        # Existing user profile must be preserved by default
        custom_profile = b"# user custom profile\nftpsrv.elf\n!5000\nkstuff.elf\n"
        client = MockFtpClient({
            "/data/vice_machine/profiles/01_vicefx_fsr4_lite.txt": custom_profile,
        })
        backup_root = tmp_path / "backups"

        summary = vice_sync.sync_to_ps5(
            client,
            payloads_dir=payloads_dir,
            manifest_path=manifest_path,
            backup_root=backup_root,
        )
        assert "/data/vice_machine/profiles/01_vicefx_fsr4_lite.txt" in summary["skipped_profiles"]
        assert client.files["/data/vice_machine/profiles/01_vicefx_fsr4_lite.txt"] == custom_profile
        assert client.files["/data/vice_machine/payloads/ps5-vicefx.elf"] == elf_data
        assert Path(summary["backup_dir"]).is_dir()

        # Tampered manifest must fail before upload
        bad_manifest = tmp_path / "bad_manifest.json"
        bad_manifest.write_text(json.dumps({"payloads": {"ps5-vicefx.elf": "0" * 64}}), encoding="utf-8")
        try:
            vice_sync.collect_verified_payloads(payloads_dir, bad_manifest)
            raise AssertionError("Expected SHA-256 mismatch error")
        except ValueError:
            pass


def test_preset_and_rollback():
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        backup_root = tmp_path / "backups"
        old_vt = b"fps=30\n"
        client = MockFtpClient({
            "/data/vicetuner/config.txt": old_vt,
            "/data/vice_machine/config.json": b'{"default_profile": "01_vicefx_fsr4_lite.txt"}\n',
        })

        summary = vice_sync.sync_to_ps5(
            client,
            backup_root=backup_root,
            preset_name="base-40fps",
        )
        assert summary["applied_preset"] == "base-40fps"
        assert b"fps=40\n" in client.files["/data/vicetuner/config.txt"]
        assert b"drs=0\n" in client.files["/data/vicetuner/config.txt"]
        cfg = json.loads(client.files["/data/vice_machine/config.json"].decode("utf-8"))
        assert cfg["default_profile"] == "02_vicetuner_40fps.txt"

        # Rollback restores previous vicetuner config & vice_machine config.json
        restored = vice_sync.rollback_snapshot(client, backup_root, "latest")
        assert "/data/vicetuner/config.txt" in restored
        assert client.files["/data/vicetuner/config.txt"] == old_vt


def test_fetch_last_run_log():
    client = MockFtpClient({
        "/data/vice_machine/last_run.log": b"[+0ms] start version=0.2.0-beta.4\n[+120ms] send done OnionHEN.elf rc=0\n",
    })
    log_text = vice_sync.fetch_last_run_log(client)
    assert "OnionHEN.elf rc=0" in log_text

    empty_client = MockFtpClient({})
    try:
        vice_sync.fetch_last_run_log(empty_client)
        raise AssertionError("Expected FileNotFoundError when last_run.log is missing")
    except FileNotFoundError:
        pass


def test_preset_dirs_and_smart_backup():
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        backup_root = tmp_path / "backups"
        heavy_payload = make_dummy_elf(b"big-vicefx")
        client = MockFtpClient({
            "/data/vice_machine/payloads/ps5-vicefx.elf": heavy_payload,
            "/data/vice_machine/config.json": b'{"default_profile": "01_vicefx_fsr4_lite.txt"}\n',
        })
        client.dirs.add("/data/viceFx/ps5-fg-gens1")
        summary = vice_sync.sync_to_ps5(
            client,
            backup_root=backup_root,
            preset_name="base-fsr4",
        )
        assert "/data/viceFx/ps5-fg-gens0" in client.dirs
        assert "/data/viceFx/ps5-fg-patch-120hz" in client.dirs
        assert "/data/viceFx/ps5-fg-upscaler-taa" in client.dirs
        assert "/data/viceFx/ps5-fg-upscaler-fsr4" in client.dirs
        assert "/data/viceFx/ps5-fg-gens1" not in client.dirs
        assert "/data/viceFx/ps5-fg-menukey-l3r3" in summary["preset_removed_dirs"]
        assert "/data/viceFx/ps5-fg-gens0" in summary["preset_dirs"]
        assert "/data/viceFx/ps5-fg-gens1" in summary["preset_removed_dirs"]
        # Smart backup skips heavy payloads/ when payloads_dir is not being synced
        snap_manifest = json.loads((Path(summary["backup_dir"]) / "backup_manifest.json").read_text())
        assert "/data/vice_machine/payloads/ps5-vicefx.elf" not in snap_manifest["files"]


def test_fetch_ps5_status():
    client = MockFtpClient({
        "/data/pldmgr/payloads/local/vice-machine-webkit/meta.json": b'{"filename": "ViceMachine_WebKit_v0.4.0.elf"}',
        "/data/vice_machine/last_run.log": (
            b"[+5ms] start version=0.4.0 slot=01_vicefx_fsr4_lite.txt default=01_vicefx_fsr4_lite.txt\n"
            b"[+10ms] session=cold\n"
            b"[+12ms] profile=01_vicefx_fsr4_lite.txt\n"
            b"[+30ms] webkit dismiss to home uid=0x1 rc=0x0\n"
            b"[+17653ms] send done ps5-vicefx.elf rc=0 bytes=37575968 dt=605ms errno=0\n"
            b"[+24800ms] launch title=PPSA38500 uid=1 init_rc=0x0 app_id=0x18\n"
            b"[+68000ms] summary ok=7 fail=0 skip=0 aborted=0 post_aborted=0\n"
        ),
        "/data/viceFx/ps5-fg-status.txt": b"v=1 fg=0 gens=0 base=4450 out=4450 ups=fsr4 rin=1920x1080 rout=2560x1440 gpu=2240 gb=100 dyn=off\n",
        "/data/ps5-vrr-unlock/lfc-even": b"",
        "/data/ps5-vrr-unlock/lfc-takeover": b"",
        "/data/vrr-lfcd.txt": b"LFC daemon v1.3.9 fw 0x13600007\n17:30:56 status: LFC plane 1 (43 flips/s) target 2107 lines (86.8 Hz)\n",
    })
    client.dirs.update({
        "/data/viceFx/ps5-fg-gens0",
        "/data/viceFx/ps5-fg-upscaler-fsr4",
        "/data/viceFx/ps5-fg-menukey-hold",
    })
    st = vice_sync.fetch_ps5_status(client)
    assert st["pldmgr_installer"] == "ViceMachine_WebKit_v0.4.0.elf"
    assert st["vicefx_live"]["fps_base"] == 44.5
    assert st["vicefx_live"]["gpu_ms"] == 22.4
    assert st["vicefx_live"]["fg"] == "0"
    assert "summary ok=7" in st["last_run"]["summary"]
    assert st["boot_metrics"]["version"] == "0.4.0"
    assert st["boot_metrics"]["dismiss_ms"] == 18
    assert st["boot_metrics"]["prelaunch_ms"] == 605
    assert st["boot_metrics"]["launch_ms"] == 24800
    assert st["boot_metrics"]["baseline_ok"] is True
    assert st["vrr_status"]["version"] == "v1.3.9"
    assert st["vrr_status"]["flags"] == ["lfc-even", "lfc-takeover"]
    assert "86.8 Hz" in st["vrr_status"]["last_line"]
    assert "ps5-fg-upscaler-fsr4" in st["vicefx_flags"]
    assert st["vicefx_warnings"] == []


def test_install_pldmgr_payload():
    with tempfile.TemporaryDirectory() as tmp:
        elf_path = Path(tmp) / "ViceMachine_WebKit_v0.4.0.elf"
        elf_bytes = make_dummy_elf(b"vmch-040")
        elf_path.write_bytes(elf_bytes)

        client = MockFtpClient({
            "/data/pldmgr/payloads/local/vice-machine-webkit/ViceMachine_WebKit_v0.3.2.elf": make_dummy_elf(b"old"),
        })
        res = vice_sync.install_pldmgr_payload(client, str(elf_path))
        assert res["version"] == "v0.4.0"
        assert res["verified_readback"] is True
        assert client.files["/data/pldmgr/payloads/local/vice-machine-webkit/ViceMachine_WebKit_v0.4.0.elf"] == elf_bytes
        # Previous ELF preserved for instant rollback
        assert "/data/pldmgr/payloads/local/vice-machine-webkit/ViceMachine_WebKit_v0.3.2.elf" in client.files
        meta = json.loads(client.files["/data/pldmgr/payloads/local/vice-machine-webkit/meta.json"].decode("utf-8"))
        assert meta["filename"] == "ViceMachine_WebKit_v0.4.0.elf"

        # Test remote tag path via mock downloader
        def fake_dl(tag, repo):
            data = make_dummy_elf(b"remote-040")
            return f"ViceMachine_WebKit_{tag}.elf", tag, data, vice_sync.sha256_bytes(data)

        res2 = vice_sync.install_pldmgr_payload(client, "v0.4.0", download_fn=fake_dl)
        assert res2["filename"] == "ViceMachine_WebKit_v0.4.0.elf"


def test_discover_ps5_host():
    with tempfile.TemporaryDirectory() as tmp:
        last_host = Path(tmp) / "last_host"

        def fake_probe(host, port, timeout):
            if host == "10.177.64.188" and port == 2121:
                return "220 ftpsrv ready"
            if host == "10.177.64.5" and port == 2121:
                return "220 Generic FTP"
            return None

        found = vice_sync.discover_ps5_host(
            port=2121,
            subnet="10.177.64.0/24",
            last_host_file=last_host,
            probe_fn=fake_probe,
        )
        assert found == "10.177.64.188", f"Expected ftpsrv host, got {found}"
        assert last_host.read_text(encoding="utf-8").strip() == "10.177.64.188"

        # Fast-path cached lookup (should hit 10.177.64.188 without scanning subnet)
        calls = []
        def cached_probe(host, port, timeout):
            calls.append(host)
            return "220 ftpsrv ready" if host == "10.177.64.188" else None

        found_cached = vice_sync.discover_ps5_host(
            port=2121,
            last_host_file=last_host,
            probe_fn=cached_probe,
        )
        assert found_cached == "10.177.64.188"
        assert calls == ["10.177.64.188"]


def test_ftp_client_strict_errors_cache_and_verify():
    import ftplib

    class FakeLowFtp:
        def __init__(self):
            self.list_calls = 0
            self.stored = {}
            self.bad_size = False
            self.drop_next_read = False

        def retrlines(self, cmd, cb):
            self.list_calls += 1
            if cmd.endswith("/missing"):
                raise ftplib.error_perm("550 No such directory")
            cb("-rw-r--r-- 1 0 0 10 Jan 1 00:00 01_vicefx_fsr4_lite.txt")

        def retrbinary(self, cmd, cb):
            if self.drop_next_read:
                raise ConnectionResetError("FTP drop")
            path = cmd.split(" ", 1)[1]
            if path not in self.stored:
                raise ftplib.error_perm("550 File not found")
            cb(self.stored[path])

        def mkd(self, d):
            pass

        def storbinary(self, cmd, fp):
            path = cmd.split(" ", 1)[1]
            self.stored[path] = fp.read()

        def size(self, path):
            if self.bad_size:
                return 1
            return len(self.stored[path])

    c = vice_sync.FtpClient("127.0.0.1", 2121)
    c.ftp = FakeLowFtp()

    # Directory listing is cached until invalidated
    assert c.list_dir("/data/vice_machine/profiles") == ["01_vicefx_fsr4_lite.txt"]
    assert c.file_exists("/data/vice_machine/profiles/01_vicefx_fsr4_lite.txt")
    assert c.ftp.list_calls == 1

    # Missing dir returns [] cleanly; missing file returns None
    assert c.list_dir("/missing") == []
    assert c.read_file("/data/vice_machine/nope.txt") is None

    # Transport error must propagate (never swallowed during backup)
    c.ftp.drop_next_read = True
    try:
        c.read_file("/data/vice_machine/config.json")
        raise AssertionError("Expected ConnectionResetError to propagate")
    except ConnectionResetError:
        pass
    c.ftp.drop_next_read = False

    # Upload verification succeeds when size & SHA-256 match
    payload = make_dummy_elf(b"verify-ok")
    c.write_file("/data/vice_machine/payloads/test.elf", payload, verify_sha256=True)

    # Size mismatch raises IOError immediately
    c.ftp.bad_size = True
    try:
        c.write_file("/data/vice_machine/payloads/test.elf", payload)
        raise AssertionError("Expected IOError on size mismatch")
    except IOError:
        pass


def test_update_pldmgr_manifest():
    import subprocess
    import sys

    script = REPO_ROOT / "tools" / "update_pldmgr_manifest.py"
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        manifest = tmp_path / "payloads.json"
        manifest.write_text((REPO_ROOT / "pldmgr" / "payloads.json").read_text(encoding="utf-8"), encoding="utf-8")
        digest = "a" * 64
        sums = tmp_path / "SHA256SUMS.txt"
        sums.write_text(f"{digest}  ViceMachine_WebKit_v0.3.2.elf\n", encoding="utf-8")

        subprocess.check_call([
            sys.executable, str(script),
            "--version", "v0.3.2",
            "--sha256sums", str(sums),
            "--date", "2026-12-27",
            "--manifest", str(manifest),
        ])
        subprocess.check_call([
            sys.executable, str(script),
            "--check",
            "--manifest", str(manifest),
        ])
        updated = json.loads(manifest.read_text(encoding="utf-8"))
        entry = updated["payloads"][0]
        assert entry["version"] == "v0.3.2"
        assert entry["filename"] == "ViceMachine_WebKit_v0.3.2.elf"
        assert entry["checksum"] == digest
        assert entry["last_update"] == "2026-12-27"


def test_run_doctor():
    elf_ok = make_dummy_elf(b"payload-ok")
    lfcd_loop = "LFC daemon v1.3.9 fw 0x13600007\n" + (
        "22:10:34 registers changed to 1525/1525 by someone else, hands off\n" * 6
    )
    client = MockFtpClient({
        "/data/vice_machine/config.json": json.dumps({
            "default_profile": "03_vicefx_leonida.txt",
            "auto_launch_title": "PPSA38500",
            "leonida_elf": "LeonidaLoader_v0.7.1.elf",
        }).encode("utf-8"),
        "/data/vice_machine/profiles/03_vicefx_leonida.txt": (
            b"ftpsrv.elf\n!5000\nkstuff.elf\n!7000\nOnionHEN.elf\n!3000\n"
            b"ps5-vicefx.elf\n!1000\nps5debug-NG.elf\n!1000\n# @leonida\n"
        ),
        "/data/vice_machine/payloads/ftpsrv.elf": elf_ok,
        "/data/vice_machine/payloads/kstuff.elf": elf_ok,
        "/data/vice_machine/payloads/OnionHEN.elf": elf_ok,
        "/data/vice_machine/payloads/ps5-vicefx.elf": elf_ok,
        "/data/vice_machine/payloads/ps5debug-NG.elf": elf_ok,
        "/data/vice_machine/payloads/LeonidaLoader_v0.7.1.elf": elf_ok,
        "/data/pldmgr/payloads/local/vice-machine-webkit/meta.json": b'{"filename": "ViceMachine_WebKit_v0.4.3.elf"}',
        "/data/pldmgr/payloads/local/vice-machine-webkit/ViceMachine_WebKit_v0.4.3.elf": elf_ok,
        "/data/vice_machine/last_run.log": (
            b"[+9ms] start version=0.4.3\n[+10ms] session=cold\n[+12ms] profile=03_vicefx_leonida.txt\n"
            b"[+24ms] webkit dismiss to home rc=0\n[+1600ms] send done ps5-vicefx.elf rc=0 dt=520ms\n"
            b"[+24698ms] launch title=PPSA38500 app_id=0x18\n[+52737ms] summary ok=8 fail=0 skip=0\n"
        ),
        "/data/ps5-vrr-unlock/lfc-even": b"",
        "/data/ps5-vrr-unlock/lfc-takeover": b"",
        "/data/vrr-lfcd.txt": lfcd_loop.encode("utf-8"),
    })
    rep = vice_sync.run_doctor(client, verify_hashes=True)
    assert rep["healthy"] is True, rep["errors"]
    assert rep["checks"]["profiles"]["03_vicefx_leonida.txt"]["sacred_delays_ok"] is True
    assert rep["checks"]["profiles"]["03_vicefx_leonida.txt"]["uses_leonida"] is True
    assert rep["checks"]["vrr"]["hands_off_count"] == 6
    assert any("hands off" in w for w in rep["warnings"])
    assert "ftpsrv.elf" in rep["checks"]["payload_hashes"]

    # Sacred delay violation + missing payload must fail healthy=False
    bad_client = MockFtpClient({
        "/data/vice_machine/config.json": b'{"default_profile": "01_bad.txt"}',
        "/data/vice_machine/profiles/01_bad.txt": b"ftpsrv.elf\n!2000\nkstuff.elf\n!7000\nOnionHEN.elf\n!500\nmissing.elf\n",
        "/data/vice_machine/payloads/ftpsrv.elf": elf_ok,
        "/data/vice_machine/payloads/kstuff.elf": elf_ok,
        "/data/vice_machine/payloads/OnionHEN.elf": elf_ok,
    })
    bad_rep = vice_sync.run_doctor(bad_client)
    assert bad_rep["healthy"] is False
    assert any("5000ms" in e for e in bad_rep["errors"])
    assert any("3000ms" in e for e in bad_rep["errors"])
    assert any("missing.elf" in e for e in bad_rep["errors"])

    # FW 14.xx skip_hen=true + GoodLoader.elf fallback must stay healthy
    elnino_client = MockFtpClient({
        "/data/vice_machine/config.json": json.dumps({
            "default_profile": "03_vicefx_leonida.txt",
            "auto_launch_title": "PPSA01547",
            "leonida_elf": "LeonidaLoader_v0.8.elf",
            "skip_hen": True,
        }).encode("utf-8"),
        "/data/vice_machine/profiles/03_vicefx_leonida.txt": (
            b"ftpsrv.elf\n!5000\nkstuff.elf\n!7000\nOnionHEN.elf\n!3000\n"
            b"ps5-vicefx.elf\n!1000\nps5debug-NG.elf\n!1000\n# @leonida\n"
        ),
        "/data/vice_machine/payloads/ftpsrv.elf": elf_ok,
        "/data/vice_machine/payloads/kstuff.elf": elf_ok,
        "/data/vice_machine/payloads/ps5-vicefx.elf": elf_ok,
        "/data/vice_machine/payloads/ps5debug-NG.elf": elf_ok,
        "/data/vice_machine/payloads/GoodLoader.elf": elf_ok,
    })
    el_rep = vice_sync.run_doctor(elnino_client)
    assert el_rep["healthy"] is True, el_rep["errors"]
    assert el_rep["checks"]["config"]["leonida_elf"] == "GoodLoader.elf"
    assert any("GoodLoader.elf" in w for w in el_rep["warnings"])


def main():
    test_isolation_guard()
    test_sync_preserves_existing_and_verifies_sha256()
    test_preset_and_rollback()
    test_fetch_last_run_log()
    test_preset_dirs_and_smart_backup()
    test_fetch_ps5_status()
    test_install_pldmgr_payload()
    test_discover_ps5_host()
    test_ftp_client_strict_errors_cache_and_verify()
    test_update_pldmgr_manifest()
    test_run_doctor()
    presets = vice_sync.list_available_presets()
    assert set(("base-fsr4", "base-40fps", "pro-quality")).issubset(presets)
    for preset in presets:
        data = vice_sync.load_preset(preset)
        assert data["name"] == preset
    print("All vice-sync tests passed!")


if __name__ == "__main__":
    main()
