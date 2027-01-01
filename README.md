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
2. Install and run **`ViceMachine_WebKit_v0.6.2.elf`** once (or run `vice-machine-webkit-host.py` from PC).
3. On first install, Vice Machine automatically:
   - Creates `/data/vice_machine/` (`config.json`, `payload_sources.json`, and 5 profiles), `/data/viceFx/ps5-fg-game-graphics.txt` (7 surgical rows for Base PS5 `1080p→1440p`), and `/data/ps5-vrr-unlock/lfc-takeover` without overwriting any existing user files.
   - Reuses any payloads already installed in `/data/pldmgr/payloads/` (read-only) and downloads only missing base ELFs (`ftpsrv`, `kstuff`, `OnionHEN`, `vrr-on`, `ps5-vicefx`, `ps5debug-NG`, `pldmgr`, `vicetuner`, and `wheelpad.elf` from `ps5-g29-ffb`) natively over PS5 HTTPS (`libSceHttp2`, offline-safe).
   - Registers the **Vice Machine** Home Screen tile (`VMCH00001`) and dismisses the browser to Home.

> **Optional:** Profile 3 (`FSR4 + Leonida`) auto-detects `LeonidaLoader*.elf` in `/data/vice_machine/payloads/` or `/data/pldmgr/payloads/`. If Leonida is not installed, it skips cleanly and still launches GTA VI with ViceFX FSR4 Lite.

## 6 Minimalist Profiles

| # | Profile | Description |
| --- | --- | --- |
| 1 | **FSR4 Lite** *(Default)* | `ViceFX FSR4-SOLIZ LITE` (`1080p→1440p`, `120 Hz`, `fg=0`, `skip-taa`, `lodbias-auto`, `rcas-low`, `Anti-Lag v3`, 7-row `gamegfx`) + VRR → GTA VI |
| 2 | **40 FPS** | `ViceTuner` (`1664×936`, `40 FPS`, `120 Hz LFC`, `fg=0`) + VRR → GTA VI |
| 3 | **Leonida** | `ViceFX FSR4 Lite` + `@wait-vicefx` settle guard + auto-detected `@leonida` → GTA VI |
| 4 | **Orbis OS** | Clean environment (`ftpsrv` → `kstuff` → `OnionHEN` → `ps5debug-NG` → `vrr-on` → `pldmgr`), returns to Home |
| 5 | **Conducción / Driving** | `ViceFX FSR4 Lite` + VRR + **[ps5-g29-ffb](https://github.com/ThePajaXD/ps5-g29-ffb)** (`wheelpad.elf`: native Logitech G29 100 Hz FFB, 24-class GTA VI read-only telemetry, 24V 3A `safe_mode`, DualSense on-foot priority, clutch handbrake `R1`, live Web Cockpit `:26452`) → GTA VI |
| 6 | **QSSR *(Experimental)*** | `VI.QSSR` (`1080p→1440p`, isolated from ViceFX `0x8F6B000` cave) + VRR + 1-shot XML patches → GTA VI *(requires your own `libScePsmlMfsr2b.prx` in `/data/VI-QSSR/`)* |

## Vice Machine Ecosystem (Main Hub)

**Vice Machine** is the main hub project for our GTA VI PS5 suite, integrating companion modules automatically:

| Repository | Role in Ecosystem |
| --- | --- |
| **[ThePajaXD/vice-machine](https://github.com/ThePajaXD/vice-machine)** | **Main Project (Hub)** — Offline PS5 WebKit launcher (`VMCH00001`), profiles `01`–`05`, zero-PC payload sync, and `tools/vice-sync` CLI |
| **[ThePajaXD/ps5-g29-ffb](https://github.com/ThePajaXD/ps5-g29-ffb)** | **Official Driving / FFB Module** — Native Logitech G29 Force Feedback, 24-class GTA VI 6-DOF read-only telemetry, Clutch Handbrake (`R1`), and live Web Cockpit (`:26452`) powering Profile `05` |
| **[ThePajaXD/ps5-freesync-vrr-unlock](https://github.com/ThePajaXD/ps5-freesync-vrr-unlock)** | **VRR / FreeSync LFC Module** — HDMI 2.0(b) FreeSync & LFC stabilizer (`vrr-on.elf`) used across Profiles `01`–`05` |

## Highlights (`v0.6.2`)

- **Native One-Shot XML Patcher & Ultra-Lean Gaming Profiles:** With `"skip_hen": true` in `config.json`, `vice_runner` skips `OnionHEN` (~37 MB / `!3000 ms`), preserves native `70 °C` fan control, and applies your enabled XML game patches (verified by Title ID + `AppVer` + `mdbg_copyin` readback) in `< 50 ms` with **zero resident RAM**; gaming profiles (`01`/`02`/`05`) also omit idle `ps5debug-NG`/`pldmgr` daemons (kept on `04 Orbis OS` and loaded on-demand by `ACTION:LEONIDA`).

- **Minimalist 5-icon monochrome UI:** Pure inline SVG icons including dedicated **Conducción (`G29 · FFB`)** tile (zero PNG bitmap decoding, zero CSS transitions, 10 Hz DualSense polling stopped on launch, max 8 DOM log lines) for minimal PS5 WebKit RAM pressure.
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

- `webkit-installer/` — Native PS5 installer (`VMCH00001`, `:18184`), `payload_fetcher.c` (`libSceHttp2` + FIPS 180-4 SHA-256), minimalist 5-icon launcher UI, 64 KiB streaming `vice_runner.c`, and build/ASan+UBSan test tooling.
- `profiles/` — Default `config.json`, editable FW `13.60`-safe profiles (`01`–`05`), and `profiles/defaults/` (`ps5-fg-game-graphics.txt`, `payload_sources.json`).
- `pldmgr/payloads.json` — Auto-updated Payload Manager custom repository manifest.
- `tools/vice-sync` — Stdlib Python companion CLI + unit test suite (`tools/test_vice_sync.py`) + opt-in presets (`tools/presets/`).
- `.github/workflows/` — Automated validation, PS5 SDK `v0.50` builds, GitHub Releases, and manifest sync.

## Legal & Clean-Room Policy

This repository contains only original source code, build tooling, scripts, and documentation. No proprietary firmware, Sony files, or third-party exploit/payload binaries are committed here.
