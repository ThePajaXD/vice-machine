# Vice Machine

> **Español:** Ver [README.es.md](README.es.md)

Standalone offline PS5 WebKit Home Screen launcher and profile kit for **GTA VI (`PPSA38500`)** — install once via **Payload Manager (`pldmgr`)** with zero PC required.

- **Title ID:** `VMCH00001`
- **Local AppCache Port:** `:18184` (isolated from `:18181`–`:18183`)
- **Isolated PS5 Data Dir:** `/data/vice_machine/` (never touches `/data/ps5_autoloader/`)
- **Target Firmware:** PS5 `3.00–13.60` (tested on Base PS5 `CFI-1215A`, FW `13.60`)
- **Author:** `@ThePajaXD` · **License:** MIT (100% clean-room, zero third-party binaries in git)

## 1-Click Install (Zero PC)

1. In **PS5 Payload Manager (`pldmgr`)**, add this **Custom Repository** URL:
   ```text
   https://raw.githubusercontent.com/ThePajaXD/vice-machine/main/pldmgr/payloads.json
   ```
2. Install and run **`ViceMachine_WebKit_v0.5.1.elf`** once (or run `vice-machine-webkit-host.py` from PC).
3. On first install, Vice Machine automatically:
   - Creates `/data/vice_machine/` (`config.json`, `payload_sources.json`, and 4 profiles), `/data/viceFx/ps5-fg-game-graphics.txt` (7 surgical rows for Base PS5 `1080p→1440p`), and `/data/ps5-vrr-unlock/lfc-takeover` without overwriting any existing user files.
   - Reuses any payloads already installed in `/data/pldmgr/payloads/` (read-only) and downloads only missing base ELFs (`ftpsrv`, `kstuff`, `OnionHEN`, `vrr-on`, `ps5-vicefx`, `ps5debug-NG`, `pldmgr`, `vicetuner`) natively over PS5 HTTPS (`libSceHttp2`, offline-safe).
   - Registers the **Vice Machine** Home Screen tile (`VMCH00001`) and dismisses the browser to Home.

> **Optional:** Profile 3 (`FSR4 + Leonida`) auto-detects `LeonidaLoader*.elf` in `/data/vice_machine/payloads/` or `/data/pldmgr/payloads/`. If Leonida is not installed, it skips cleanly and still launches GTA VI with ViceFX FSR4 Lite.

## 4 Minimalist Profiles

| # | Profile | Description |
| --- | --- | --- |
| 1 | **FSR4 Lite** *(Default)* | `ViceFX FSR4-SOLIZ LITE` (`1080p→1440p`, `120 Hz`, `fg=0`, `skip-taa`, `lodbias-auto`, `rcas-low`, `Anti-Lag v3`, 7-row `gamegfx`) + VRR → GTA VI |
| 2 | **40 FPS** | `ViceTuner` (`1664×936`, `40 FPS`, `120 Hz LFC`, `fg=0`) + VRR → GTA VI |
| 3 | **Leonida** | `ViceFX FSR4 Lite` + `@wait-vicefx` settle guard + auto-detected `@leonida` → GTA VI |
| 4 | **Orbis OS** | Clean environment (`ftpsrv` → `kstuff` → `OnionHEN` → `ps5debug-NG` → `vrr-on` → `pldmgr`), returns to Home |

## Highlights (`v0.5.1`)

- **Minimalist 4-icon monochrome UI:** Pure inline SVG icons (zero PNG bitmap decoding, zero CSS transitions, 10 Hz DualSense polling stopped on launch, max 8 DOM log lines) for minimal PS5 WebKit RAM pressure.
- **Zero-PC bootstrap & `/data/pldmgr/` auto-resolution:** Embedded templates + read-only fallback into `/data/pldmgr/payloads/{local,*,repo}` + native `libSceHttp2` missing-payload sync.
- **Collision-free GTA VI launch:** Uses `# @launch-now` + dual-signal `# @wait-vicefx 180` (`ps5-fg-status.txt` or `ps5-lsfg-ok.txt`) so ViceFX claims `0x8f6b000` cleanly before `ps5debug-NG` and `LeonidaLoader` attach (~50–52 s cold boot, 0 errors, `14 ms` WebKit dismiss via `libSceShellUIUtil`).
- **RAM-only Warm-Boot Guard:** Detects active sessions via `KERN_PROC_ALL` / `:2121`, blocks `kstuff`/`OnionHEN` re-injection, and offers safe on-demand actions (`Launch Leonida`, `Open GTA VI`, `Restart GTA VI`).
- **Companion CLI (`tools/vice-sync`):** Zero-dependency Python tool with `--discover`, `--doctor`, `--status`, `--logs`, `--install-pldmgr`, SHA-256 verification, automatic backups, `--rollback`, and opt-in presets.

## Quick Usage (`tools/vice-sync`)

```bash
# Auto-discover PS5 FTP and audit payloads, FW 13.60 sacred delays, VRR & ViceFX
./tools/vice-sync --discover --doctor

# Show live ViceFX FPS/flags, boot timings & installed pldmgr version
./tools/vice-sync --discover --status

# One-command update of ViceMachine_WebKit.elf in PS5 pldmgr (with SHA-256 read-back)
./tools/vice-sync --discover --install-pldmgr latest

# Sync profiles & SHA-256 verified payloads (automatic backup, preserves user configs)
./tools/vice-sync --discover --payloads-dir ./local-payloads --verify-upload

# Restore latest backup snapshot / read /data/vice_machine/last_run.log
./tools/vice-sync --discover --rollback latest
./tools/vice-sync --discover --logs
```

## Repository Layout

- `webkit-installer/` — Native PS5 installer (`VMCH00001`, `:18184`), `payload_fetcher.c` (`libSceHttp2`), minimalist 4-icon launcher UI, 64 KiB streaming `vice_runner.c`, and build/test tooling.
- `profiles/` — Default `config.json`, editable FW `13.60`-safe profiles (`01`–`04`), and `profiles/defaults/` (`ps5-fg-game-graphics.txt`, `payload_sources.json`).
- `pldmgr/payloads.json` — Auto-updated Payload Manager custom repository manifest.
- `tools/vice-sync` — Stdlib Python companion CLI + unit test suite (`tools/test_vice_sync.py`) + opt-in presets (`tools/presets/`).
- `.github/workflows/` — Automated validation, PS5 SDK `v0.50` builds, GitHub Releases, and manifest sync.

## Legal & Clean-Room Policy

This repository contains only original source code, build tooling, scripts, and documentation. No proprietary firmware, Sony files, or third-party exploit/payload binaries are committed here.
