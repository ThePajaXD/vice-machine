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
| Visual Style | Vice City neon / dark minimal | Matches `PS Machine Beta` visual polish and clarity |

---

## 2. On-PS5 Directory Layout

```text
/data/vice_machine/
├── config.json                 # Default profile, countdown_sec (default 3), auto_launch_title ("PPSA38500")
├── payloads/                   # External payloads (updated via FTP / vice-sync, no app reinstall needed)
│   ├── ftpsrv.elf
│   ├── kstuff.elf
│   ├── OnionHEN.elf
│   ├── vrr-on.elf
│   ├── ps5-vicefx.elf
│   ├── vicetuner.elf
│   └── LeonidaLoader_v0.7.1.elf
└── profiles/                   # Plain-text editable payload chains (one entry per line, optional !delay)
    ├── 01_vicefx_fsr4_fg.txt   # Default: ViceFX FSR4 + FG X2
    ├── 02_vicetuner_40fps.txt  # ViceTuner 40 FPS native
    └── 03_vicefx_leonida.txt   # ViceFX + Leonida v0.7.1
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

## 4. Default Profiles

1. **`ViceFX FSR4 + FG X2` (Default):**
   - `ftpsrv.elf` -> `kstuff.elf` -> `OnionHEN.elf` -> `vrr-on.elf` -> `ps5-vicefx.elf`
   - Verified baseline on PS5 Base (`CFI-1215A`, FW `13.60`, `1440p` `48–120 Hz` VRR): ViceFX `v1.1.2` (`FSR4-SOLIZ LITE`, `1080p -> 1440p`, `upscale-keep`, `UNLOCK FG 120HZ` `X2`, `Anti-Lag v3`, `qualitylock` + `weather-story` flags).
2. **`ViceTuner 40 FPS nativo`:**
   - `ftpsrv.elf` -> `kstuff.elf` -> `OnionHEN.elf` -> `vrr-on.elf` -> `vicetuner.elf`
   - Fallback native 40 FPS profile (no frame generation).
3. **`ViceFX + Leonida v0.7.1`:**
   - `ftpsrv.elf` -> `kstuff.elf` -> `OnionHEN.elf` -> `vrr-on.elf` -> `ps5-vicefx.elf` -> `LeonidaLoader_v0.7.1.elf`
   - Mod menu session on demand.

---

## 5. Companion PC/Mac Tool (`vice-sync`)

Python CLI (`tools/vice-sync` or `vice_sync.py`) for maintaining `/data/vice_machine/` over PS5 FTP (`ftpsrv`):

- **Manifest & Integrity:** Downloads or stages upstream payloads locally and verifies **SHA-256** checksums before uploading.
- **Automatic Backup & Rollback:** Snapshots existing `/data/vice_machine/` payloads and profiles locally before any write, with one-command `--rollback`.
- **Safe Config Handling:** Preserves existing user configs (`/data/viceFx/`, `/data/vicetuner/`, `/data/OnionHEN/`, `/data/vice_machine/profiles/`) by default.
- **Opt-in Presets (`--apply-preset`):**
  - `base-fsr4` — PS5 Base `1440p` VRR FSR4 Lite + FG X2 + qualitylock
  - `base-40fps` — PS5 Base native 40 FPS ViceTuner tuned preset
  - `pro-quality` — PS5 Pro quality-focused preset

---

## 6. Repository, Build & Release CI

- **Public GitHub Repo:** `ThePajaXD/vice-machine` (MIT License)
- **Clean-room:** Zero proprietary binaries, exploits, or Sony files committed to git.
- **Bilingual Docs:** `README.md` (EN) and `README.es.md` (ES).
- **GitHub Actions CI:** Builds and publishes release artifacts (following `PS Machine` `webkit-installer` workflow):
  - `ViceMachine_WebKit.elf`
  - `vice-machine-webkit-host.py`
  - `SHA256SUMS.txt`
