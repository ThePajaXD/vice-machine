# Vice Machine (`VMCH00001`) — Design Specification (Beta)

- **Project:** Vice Machine (Beta)
- **Repository:** `https://github.com/ThePajaXD/vice-machine`
- **Author:** `@ThePajaXD` (MIT License)
- **Reference Sister Project:** [PS Machine (`PMCH00001`)](https://github.com/ThePajaXD/ps-machine)

---

## 1. Identity & Isolation

| Parameter | Value | Notes |
|---|---|---|
| App Name | `Vice Machine` (`Beta`) | Standalone PS5 Home Screen WebKit app |
| Title ID | `VMCH00001` | Isolated from `WKAL00001`, `LITE00001`, `PMCH00001` |
| AppCache / HTTP Port | `18184` | Avoids `:18181` (WKAL), `:18182` (LITE), `:18183` (PMCH) |
| PS5 Data Directory | `/data/vice_machine/` | Never modifies `/data/ps5_autoloader/` |
| Target Firmware | PS5 `3.00–13.60` | Lightweight offline WebKit architecture |
| Visual Style | Monochrome black/white minimal | Instant zero-blur render & max PS5 WebKit RAM headroom |

---

## 2. On-PS5 Directory Layout

```text
/data/vice_machine/
├── config.json                 # Default profile, countdown_sec (default 3), auto_launch_title ("PPSA38500")
├── icon0.png                   # Optional user-supplied Home Screen tile icon (auto-applied on install)
├── last_run.log                # Flushed/fsynced per-ELF execution log from vice_runner.elf (readable via vice-sync --logs)
├── payloads/                   # External payloads (updated via FTP / vice-sync, no app reinstall needed)
│   ├── ftpsrv.elf
│   ├── kstuff.elf
│   ├── OnionHEN.elf
│   ├── ps5debug-NG.elf
│   ├── vrr-on.elf
│   ├── ps5-vicefx.elf
│   ├── vicetuner.elf
│   ├── pldmgr.elf
│   └── LeonidaLoader_v0.7.1.elf
└── profiles/                   # Plain-text editable payload chains (one entry per line, optional !delay, # @no-auto-launch)
    ├── 01_vicefx_fsr4_lite.txt # Default: ViceFX FSR4 Lite (NO Frame Gen) + full Orbis OS services
    ├── 02_vicetuner_40fps.txt  # ViceTuner 40 FPS native (NO Frame Gen) + full Orbis OS services
    ├── 03_vicefx_leonida.txt   # ViceFX FSR4 Lite + Leonida v0.7.1
    └── 04_orbis_clean.txt      # Clean Orbis OS services (other games, # @no-auto-launch)
```

---

## 3. Boot UX & Injection Flow

1. **Cold boot (not yet jailbroken):**
   - App opens offline on PS5 Home Screen (`VMCH00001`).
   - Displays the selected profile with a **~3 second countdown** (1-click / zero-input default launch).
   - DualSense D-Pad / L1-R1 / Cross / Circle allows pausing the countdown and switching between profiles before injection starts.
   - Injects the selected profile chain sequentially from `/data/vice_machine/payloads/`.
   - After injection completes, returns to Home / auto-launches GTA VI (`PPSA38500`, `2 s` delay).

2. **Warm boot (already jailbroken — Anti-Double-kstuff Guard):**
   - Detects active jailbreak/kernel state before attempting exploit or payload injection.
   - **Blocks** `kstuff` and `OnionHEN` from running a second time (prevents kernel panic).
   - Shows a safe action menu:
     - `Lanzar solo Leonida` (injects `LeonidaLoader` on-demand)
     - `Abrir GTA VI` (launches `PPSA38500` directly)
     - `Volver al menú` / status telemetry

---

## 4. Default Profiles (No Frame Gen, Full Orbis OS Parity)

1. **`ViceFX FSR4 Lite (sin FG)` (Default — `01_vicefx_fsr4_lite.txt`):**
   - `ftpsrv.elf` -> `!5000` -> `kstuff.elf` -> `!7000` -> `OnionHEN.elf` -> `!3000` -> `ps5debug-NG.elf` -> `!1000` -> `vrr-on.elf` -> `!1000` -> `ps5-vicefx.elf` -> `!1000` -> `pldmgr.elf`
   - Verified baseline on PS5 Base (`CFI-1215A`, FW `13.60`, `1440p` VRR): ViceFX `v1.1.2` (`FSR4-SOLIZ LITE`, `1080p -> 1440p`, `upscale-keep`, **`fg=0` / `gens0` — NO Frame Generation**, `Anti-Lag v3`, `qualitylock` + `weather-story` + `noblur` flags). Auto-launches `PPSA38500` after `2 s`.
2. **`ViceTuner 40 FPS nativo` (`02_vicetuner_40fps.txt`):**
   - Full Orbis OS base chain + `vicetuner.elf` + `pldmgr.elf`. Fallback native 40 FPS profile (no frame generation). Auto-launches `PPSA38500` after `2 s`.
3. **`ViceFX FSR4 Lite + Leonida v0.7.1` (`03_vicefx_leonida.txt`):**
   - Full Orbis OS base chain + `ps5-vicefx.elf` + `pldmgr.elf` + `LeonidaLoader_v0.7.1.elf`. Mod menu session on demand. Auto-launches `PPSA38500` after `2 s`.
4. **`Orbis OS limpio` (`04_orbis_clean.txt`, `# @no-auto-launch`):**
   - `ftpsrv.elf` -> `kstuff.elf` -> `OnionHEN.elf` -> `ps5debug-NG.elf` -> `vrr-on.elf` -> `pldmgr.elf` (no GTA VI hooks). Returns cleanly to Orbis OS Home Screen for other games.

---

## 5. Companion PC/Mac Tool (`vice-sync`)

Python CLI (`tools/vice-sync` or `vice_sync.py`) for maintaining `/data/vice_machine/` over PS5 FTP (`ftpsrv`):

- **Manifest & Integrity:** Downloads or stages upstream payloads locally and verifies **SHA-256** checksums before uploading.
- **Automatic Backup & Rollback:** Snapshots existing `/data/vice_machine/` payloads and profiles locally before any write, with one-command `--rollback`.
- **Safe Config Handling:** Preserves existing user configs (`/data/viceFx/`, `/data/vicetuner/`, `/data/OnionHEN/`, `/data/vice_machine/profiles/`) by default.
- **Opt-in Presets (`--apply-preset`):**
  - `base-fsr4` — PS5 Base `1440p` `120 Hz` VRR FSR4 Lite (`gens0` / NO Frame Gen, `menukey-hold` `L1+R1+Touchpad`, `qualitylock`)
  - `base-40fps` — PS5 Base native 40 FPS ViceTuner tuned preset
  - `pro-quality` — PS5 Pro quality-focused preset
- **Diagnostics (`--logs`):** Fetches `/data/vice_machine/last_run.log` over FTP for post-boot timing and error inspection.

---

## 6. Repository, Build & Release CI

- **Public GitHub Repo:** `ThePajaXD/vice-machine` (MIT License)
- **Clean-room:** Zero proprietary binaries, exploits, or Sony files committed to git.
- **Bilingual Docs:** `README.md` (EN) and `README.es.md` (ES).
- **GitHub Actions CI:** Builds and publishes release artifacts (following `PS Machine` `webkit-installer` workflow):
  - `ViceMachine_WebKit.elf`
  - `vice-machine-webkit-host.py`
  - `SHA256SUMS.txt`
