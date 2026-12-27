#!/usr/bin/env python3
"""Update and validate pldmgr/payloads.json from a release tag & SHA256SUMS.txt."""

import argparse
import datetime
import json
from pathlib import Path
import re
import sys

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_MANIFEST = REPO_ROOT / "pldmgr" / "payloads.json"
REPO_SLUG = "ThePajaXD/vice-machine"
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
TAG_RE = re.compile(r"^v\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$")


def normalize_tag(version: str) -> str:
    v = version.strip()
    if not v.startswith("v"):
        v = "v" + v
    if not TAG_RE.match(v):
        raise ValueError(f"Invalid version tag: {version!r}")
    return v


def parse_sha256sums(path: Path, filename: str) -> str:
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line:
            continue
        parts = line.split()
        if len(parts) < 2:
            continue
        digest = parts[0].lower()
        target = parts[-1].lstrip("*")
        if Path(target).name == filename:
            if not SHA256_RE.match(digest):
                raise ValueError(f"Invalid SHA-256 digest for {filename}: {digest!r}")
            return digest
    raise FileNotFoundError(f"Entry {filename!r} not found in {path}")


def validate_manifest(data: dict) -> None:
    if not isinstance(data, dict) or not isinstance(data.get("payloads"), list) or not data["payloads"]:
        raise ValueError("Manifest must contain a non-empty 'payloads' list")
    entry = next((p for p in data["payloads"] if p.get("id") == "vice-machine-webkit"), None)
    if entry is None:
        raise ValueError("Missing payload entry with id='vice-machine-webkit'")

    tag = normalize_tag(str(entry.get("version", "")))
    expected_filename = f"ViceMachine_WebKit_{tag}.elf"
    expected_url = f"https://github.com/{REPO_SLUG}/releases/download/{tag}/{expected_filename}"

    if entry.get("filename") != expected_filename:
        raise ValueError(f"filename mismatch: {entry.get('filename')!r} != {expected_filename!r}")
    if entry.get("url") != expected_url:
        raise ValueError(f"url mismatch: {entry.get('url')!r} != {expected_url!r}")
    if entry.get("source_direct") != expected_url:
        raise ValueError(f"source_direct mismatch: {entry.get('source_direct')!r} != {expected_url!r}")

    checksum = str(entry.get("checksum", "")).lower()
    if not SHA256_RE.match(checksum):
        raise ValueError(f"Invalid checksum: {checksum!r}")

    last_update = str(entry.get("last_update", ""))
    if not DATE_RE.match(last_update):
        raise ValueError(f"Invalid last_update date: {last_update!r}")


def update_manifest(
    manifest_path: Path,
    version: str,
    checksum: str,
    date_str: str = None,
) -> dict:
    tag = normalize_tag(version)
    digest = checksum.strip().lower()
    if not SHA256_RE.match(digest):
        raise ValueError(f"Invalid SHA-256 checksum: {checksum!r}")
    today = date_str or datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d")
    if not DATE_RE.match(today):
        raise ValueError(f"Invalid date format (expected YYYY-MM-DD): {today!r}")

    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    entry = next((p for p in data.get("payloads", []) if p.get("id") == "vice-machine-webkit"), None)
    if entry is None:
        raise ValueError("Missing payload entry with id='vice-machine-webkit'")

    filename = f"ViceMachine_WebKit_{tag}.elf"
    url = f"https://github.com/{REPO_SLUG}/releases/download/{tag}/{filename}"

    entry["filename"] = filename
    entry["url"] = url
    entry["source_direct"] = url
    entry["version"] = tag
    entry["last_update"] = today
    entry["checksum"] = digest

    validate_manifest(data)
    manifest_path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return data


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Validate or update pldmgr/payloads.json")
    p.add_argument("--manifest", type=Path, default=DEFAULT_MANIFEST)
    p.add_argument("--check", action="store_true", help="Validate manifest schema & consistency")
    p.add_argument("--version", help="Release tag (e.g. v0.3.2)")
    p.add_argument("--sha256sums", type=Path, help="Path to SHA256SUMS.txt from build")
    p.add_argument("--checksum", help="Explicit 64-char SHA-256 hex digest")
    p.add_argument("--date", help="Release date YYYY-MM-DD (default: UTC today)")
    args = p.parse_args(argv)

    if args.check:
        data = json.loads(args.manifest.read_text(encoding="utf-8"))
        validate_manifest(data)
        print(f"Manifest OK: {args.manifest}")
        return 0

    if not args.version:
        print("Error: --version is required unless --check is set", file=sys.stderr)
        return 2

    tag = normalize_tag(args.version)
    filename = f"ViceMachine_WebKit_{tag}.elf"
    if args.checksum:
        digest = args.checksum
    elif args.sha256sums:
        digest = parse_sha256sums(args.sha256sums, filename)
    else:
        print("Error: provide --sha256sums or --checksum", file=sys.stderr)
        return 2

    update_manifest(args.manifest, tag, digest, date_str=args.date)
    print(f"Updated {args.manifest} -> {tag} ({digest[:16]}...)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
