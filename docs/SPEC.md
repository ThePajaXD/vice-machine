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
├── config.json                 # Default profile, countdown_sec (default 2), auto_launch_title ("PPSA38500"), leonida_elf, fan_target_c (70)
├── icon0.png                   # Optional user-supplied Home Screen tile icon (auto-applied on install)
├── last_run.log                # Flushed/fsynced cold-boot execution log from vice_runner.elf (readable via vice-sync --logs)
├── last_action.log             # Isolated warm-boot / ACTION:* execution log (preserves cold-boot last_run.log)
├── payload_sources.json        # Official HTTPS URLs + pinned SHA-256 digests for on-console missing-payload sync
├── payloads/                   # External payloads (updated via FTP / vice-sync, no app reinstall needed)
│   ├── ftpsrv.elf
│   ├── kstuff.elf
│   ├── OnionHEN.elf
│   ├── ps5debug-NG.elf
│   ├── vrr-on.elf
│   ├── ps5-vicefx.elf
│   ├── vicetuner.elf
│   ├── pldmgr.elf
│   ├── wheelpad.elf
│   └── LeonidaLoader_v0.8.elf
└── profiles/                   # Plain-text editable payload chains (!delay, # @mkdir/@rmdir/@launch-now/@wait-vicefx/@leonida/@if-fw/@no-auto-launch)
    ├── 01_vicefx_fsr4_lite.txt # Default: ViceFX FSR4 Lite (NO Frame Gen) + @launch-now + @wait-vicefx 180 + ps5debug-NG
    ├── 02_vicetuner_40fps.txt  # ViceTuner 40 FPS native (NO Frame Gen) + full Orbis OS services
    ├── 03_vicefx_leonida.txt   # ViceFX FSR4 Lite + @launch-now + @wait-vicefx 180 + ps5debug-NG + @leonida
    ├── 04_orbis_clean.txt      # Clean Orbis OS services (other games, # @no-auto-launch)
    └── 05_fsr4_g29_wheel.txt   # ViceFX FSR4 Lite + ps5-g29-ffb (wheelpad.elf, 24V 3A safe_mode=1, cockpit :26452)
```

---

## 3. Boot UX & Injection Flow

1. **Cold boot (not yet jailbroken):**
   - App opens offline on PS5 Home Screen (`VMCH00001`).
   - Displays the selected profile with a **2 second countdown** (`L2/R2`: `1s / 2s / 3s / Manual`, 1-click / zero-input default launch).
   - DualSense D-Pad / Left Stick / L1-R1 / Cross / Circle allows pausing the countdown and switching between the 5 profiles before injection starts.
   - Injects the selected profile chain sequentially from `/data/vice_machine/payloads/` (with read-only fallback to `/data/pldmgr/payloads/`).
   - On ViceFX profiles (`01`, `03`, `05`), `@launch-now PPSA38500` launches GTA VI before `ps5debug-NG.elf` and waits for `@wait-vicefx 180` to avoid both the 25 s port-744 delay and the `0x8f6b000` collision.

2. **Warm boot (already jailbroken — Anti-Double-kstuff Guard):**
   - Detects active jailbreak/kernel state before attempting exploit or payload injection (`autoloader.js` checks `:9021`/`:2121`/`uid 0`; `vice_runner.elf` checks `:2121` and RAM-only `KERN_PROC_ALL` with `ENOMEM` retry).
   - **Blocks** `kstuff` and `OnionHEN` from running a second time (prevents kernel panic).
   - Shows a safe action menu:
     - `Lanzar solo Leonida` (`ACTION:LEONIDA`, with FSR4 compile guard + auto-`ps5debug-NG`)
     - `Abrir GTA VI` (`ACTION:LAUNCH_GAME`)
     - `Reiniciar GTA VI` (`ACTION:RESTART_GAME`)
     - `Logs`

---

## 4. Default Profiles (No Frame Gen, Full Orbis OS Parity)

1. **`ViceFX FSR4 Lite (sin FG)` (Default — `01_vicefx_fsr4_lite.txt`):**
   - `ftpsrv.elf` -> `!5000` -> `kstuff.elf` -> `!7000` -> `OnionHEN.elf` -> `!3000` -> `vrr-on.elf` -> `!1000` -> `ps5-vicefx.elf` -> `!1000` -> `pldmgr.elf` -> `@launch-now PPSA38500` -> `@wait-vicefx 180` -> `ps5debug-NG.elf`
   - Verified baseline on PS5 Base (`CFI-1215A`, FW `13.60`, `1440p` VRR): ViceFX `v1.1.2` (`FSR4-SOLIZ LITE`, `1080p -> 1440p`, `upscale-keep`, **`fg=0` / `gens0` — NO Frame Generation**, `Anti-Lag v3`, `qualitylock` + `weather-story` + `noblur` + `nodbgwait` + `fan-70`).
2. **`ViceTuner 40 FPS nativo` (`02_vicetuner_40fps.txt`):**
   - Full Orbis OS base chain + `vicetuner.elf` + `pldmgr.elf`. Fallback native 40 FPS profile (no frame generation).
3. **`ViceFX FSR4 Lite + Leonida` (`03_vicefx_leonida.txt`):**
   - Same `@launch-now` + `@wait-vicefx 180` FSR4 Lite chain followed by `ps5debug-NG.elf` + `# @leonida` (`LeonidaLoader_v0.8.elf` auto-resolved).
4. **`Orbis OS limpio` (`04_orbis_clean.txt`, `# @no-auto-launch`):**
   - `ftpsrv.elf` -> `kstuff.elf` -> `OnionHEN.elf` -> `ps5debug-NG.elf` -> `vrr-on.elf` -> `pldmgr.elf` (no GTA VI hooks). Returns cleanly to Orbis OS Home Screen for other games.
5. **`Conducción / G29 FFB` (`05_fsr4_g29_wheel.txt`):**
   - Same FSR4 Lite chain + `wheelpad.elf` (`ps5-g29-ffb`: 250 Hz steering, 100 Hz FFB `tanh()`, read-only 24-class GTA VI telemetry, `safe_mode=1`, `foot_yield=1`, `clutch_handbrake=1`, cockpit `:26452`).

---

## 5. Companion PC/Mac Tool (`vice-sync`)

Python CLI (`tools/vice-sync`) for maintaining `/data/vice_machine/` over PS5 FTP (`ftpsrv`):

- **Manifest & Integrity:** Downloads or stages upstream payloads locally and verifies **SHA-256** checksums before uploading (`--verify-upload` read-back).
- **Automatic Backup & Rollback:** Snapshots existing `/data/vice_machine/` payloads and profiles locally before any write, with one-command `--rollback`.
- **Safe Config Handling:** Preserves existing user configs (`/data/viceFx/`, `/data/vicetuner/`, `/data/OnionHEN/`, `/data/vice_machine/profiles/`) by default.
- **Opt-in Presets (`--apply-preset`):**
  - `base-fsr4` — PS5 Base `1440p` `120 Hz` VRR FSR4 Lite (`gens0` / NO Frame Gen, `menukey-hold` `L1+R1+Touchpad`, `qualitylock`)
  - `base-40fps` — PS5 Base native 40 FPS ViceTuner tuned preset
  - `pro-quality` — PS5 Pro quality-focused preset
  - `driving-g29` — FSR4 Lite + `ps5-g29-ffb` (`safe_mode=1`, `foot_yield=1`, `clutch_handbrake=1`)
- **Diagnostics (`--logs`, `--status`, `--doctor`, `--discover`, `--install-pldmgr`):** Fetches `/data/vice_machine/last_run.log`, audits sacred delays, VRR/LFC, ViceFX flags, G29 `safe_mode`, and deploys verified updates to `pldmgr`.

---

## 6. Repository, Build & Release CI

- **Public GitHub Repo:** `ThePajaXD/vice-machine` (MIT License)
- **Clean-room:** Zero proprietary binaries, exploits, or Sony files committed to git.
- **Bilingual Docs:** `README.md` (EN) and `README.es.md` (ES).
- **GitHub Actions CI:** Builds and publishes release artifacts (following `PS Machine` `webkit-installer` workflow):
  - `ViceMachine_WebKit.elf`
  - `vice-machine-webkit-host.py`
  - `SHA256SUMS.txt`
