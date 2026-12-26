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

    def read_file(self, remote_path):
        return self.files.get(remote_path)

    def file_exists(self, remote_path):
        return remote_path in self.files

    def write_file(self, remote_path, data):
        vice_sync.ensure_safe_remote_path(remote_path)
        self.files[remote_path] = data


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
        "/data/pldmgr/payloads/local/vice-machine-webkit/meta.json": b'{"filename": "ViceMachine_WebKit_v0.2.0-beta.8.elf"}',
        "/data/vice_machine/last_run.log": b"[+5ms] start version=0.2.0-beta.8\n[+22000ms] summary ok=7 fail=0\n[+24000ms] launch title=PPSA38500\n",
        "/data/viceFx/ps5-fg-status.txt": b"v=1 fg=0 gens=0 base=4450 out=4450 ups=fsr4 rin=1920x1080 rout=2560x1440 gpu=2240 gb=100 dyn=off\n",
    })
    st = vice_sync.fetch_ps5_status(client)
    assert st["pldmgr_installer"] == "ViceMachine_WebKit_v0.2.0-beta.8.elf"
    assert st["vicefx_live"]["fps_base"] == 44.5
    assert st["vicefx_live"]["gpu_ms"] == 22.4
    assert st["vicefx_live"]["fg"] == "0"
    assert "summary ok=7" in st["last_run"]["summary"]


def main():
    test_isolation_guard()
    test_sync_preserves_existing_and_verifies_sha256()
    test_preset_and_rollback()
    test_fetch_last_run_log()
    test_preset_dirs_and_smart_backup()
    test_fetch_ps5_status()
    for preset in ("base-fsr4", "base-40fps", "pro-quality"):
        data = vice_sync.load_preset(preset)
        assert data["name"] == preset
    print("All vice-sync tests passed!")


if __name__ == "__main__":
    main()
