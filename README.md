# Vice Machine (Beta)

> **Español:** Ver [README.es.md](README.es.md)

Dedicated, standalone offline PS5 WebKit Home Screen launcher and profile kit for **GTA VI (`PPSA38500`)**, built in the same clean architecture as [PS Machine (`PMCH00001`)](https://github.com/ThePajaXD/ps-machine).

- **Title ID:** `VMCH00001`
- **Local AppCache Port:** `:18184`
- **Isolated PS5 Data Dir:** `/data/vice_machine/`
- **Target Firmware:** PS5 `3.00–13.60` (WebKit offline AppCache)
- **Author:** `@ThePajaXD`
- **License:** MIT

## Highlights

- **Zero collision** with `WKAL00001` (`:18181`), `LITE00001` (`:18182`), `PMCH00001` (`:18183`), or `/data/ps5_autoloader/`.
- **1-click boot with ~3 s countdown** to your default profile, plus **DualSense profile switching** (`D-Pad`/`L1-R1`/`X`/`O`/`△`) before injection.
- **Externalized payloads** in `/data/vice_machine/payloads/` and editable profile files in `/data/vice_machine/profiles/` — update payloads without reinstalling the WebKit app.
- **Anti-double-kstuff guard:** detects an already-active session, blocks `kstuff`/`OnionHEN` re-injection, and exposes safe on-demand actions (`Launch Leonida only` / `Open GTA VI PPSA38500`).
- **Companion PC/Mac sync tool (`tools/vice-sync`):** SHA-256 verification, automatic backup & `--rollback`, and opt-in `--apply-preset` (`base-fsr4`, `base-40fps`, `pro-quality`) that preserves existing configs by default.

## Repository Layout

- `webkit-installer/` — Native PS5 installer (`VMCH00001`, `:18184`), monochrome minimal offline UI, 64 KiB streaming `vice_runner.elf`, and build tooling.
- `profiles/` — Default `config.json` and editable no-FG profile chains (`01_vicefx_fsr4_lite.txt`, `02_vicetuner_40fps.txt`, `03_vicefx_leonida.txt`, `04_orbis_clean.txt`).
- `tools/vice-sync` — Stdlib Python CLI for FTP sync, SHA-256 manifest verification, backups, rollback, and opt-in presets (`tools/presets/`).
- `.github/workflows/` — Automated validation and CI builds (`ViceMachine_WebKit.elf`, `vice-machine-webkit-host.py`, `SHA256SUMS.txt`).
- `docs/SPEC.md` — Complete design specification.

## Quick Usage (`vice-sync`)

```bash
# List opt-in presets
./tools/vice-sync --list-presets

# Dry-run sync of profiles & SHA-256 verified payloads
./tools/vice-sync --host <PS5_IP> --payloads-dir ./local-payloads --dry-run

# Sync with automatic pre-write backup (preserves existing user configs)
./tools/vice-sync --host <PS5_IP> --payloads-dir ./local-payloads

# Restore latest backup snapshot
./tools/vice-sync --host <PS5_IP> --rollback latest

# Read last cold-boot execution log (/data/vice_machine/last_run.log)
./tools/vice-sync --host <PS5_IP> --logs

# Show live ViceFX FPS/GPU telemetry, last run & installed pldmgr version
./tools/vice-sync --host <PS5_IP> --status
```

## Payload Manager (`pldmgr`) Repository

Add this custom repository URL in **PS5 Payload Manager (`pldmgr`)** to install or update `ViceMachine_WebKit.elf` directly from the console:

```text
https://raw.githubusercontent.com/ThePajaXD/vice-machine/main/pldmgr/payloads.json
```

## Status

**v0.3.1 (Stable)** — Low-RAM WebKit launcher with offline-cached `/brand-icon.png` (`128×128`), configurable `L2`/`R2` countdown (`1s/2s/3s/Manual`, default `2s`), D-Pad + left stick controls, 4 no-FG 120 Hz profiles (`# @mkdir`/`# @rmdir`/`# @launch-now`/`# @wait-vicefx` so ViceFX claims `0x8f6b000` cleanly with zero 25 s port-744 delay before `ps5debug-NG` + `LeonidaLoader` attach, `L1+R1+Touchpad` menu key), 64 KiB chunked ELF streaming, instant WebKit dismiss to Home (`libSceShellUIUtil`), interactive warm-boot guard, `/data/vice_machine/last_run.log` + `vice-sync --logs`/`--status`, and automated GitHub Releases. See [docs/SPEC.md](docs/SPEC.md).

## Legal & Clean-Room Policy

This repository contains only original source code, build tooling, scripts, and documentation. No proprietary firmware, Sony files, or third-party exploit/payload binaries are committed here.
