# Changelog

All notable changes to **Vice Machine (`VMCH00001`)** are documented in this file.

## [0.7.2] — 2027-01-02
### Reliable QSSR + Leonida Injection (`# @wait-qssr`) + Stale-PID Guard Fix + Atomic I/O Hardening
- **New `# @wait-qssr` Directive (`vice_runner.c`, `03_qssr_leonida_mod.txt`):** Waits for `VI.QSSR` to log `"QSSR: active"` in `/data/VI-QSSR/payload.log` (+3 s settle, with 25 s post-menu fallback if QSSR is off) before loading `ps5debug-NG.elf` + `LeonidaLoader_v0.8.elf`, eliminating `exit 13` (`lost the connection to ps5debug`) during GTA VI's loading screen and injecting Leonida directly into Story Mode in ~2 s.
- **Fixed `ACTION:LEONIDA` Stale ViceFX PID Reuse Bug (`vice_runner.c`):** Stopped trusting raw `kill(vfx_pid, 0)` on `/data/viceFx/ps5-fg-auto.pid` (which false-positived when `leonida-ee.elf` reused the old PID on QSSR sessions and caused a 45 s abort); now checks live process names (`vicefx`/`mvfg`) only.
- **Stability & Atomic Storage Hardening (`vice_runner.c`, `http_server.c`, `main.c`, `payload_fetcher.c`):** Added `fflush`+`fsync`+atomic `.part` renames across icon/bootstrap/settings/payload downloads, moved 16 KiB `payload_sources.json` buffer off the stack to the heap, added graceful `SIGTERM` handling in the installer, and extended `vrr-on` shutdown wait to 1500 ms using `/data/ps5-vrr-unlock/{watch.pid,lfc-active}`.

## [0.7.1] — 2027-01-01
### Real-Hardware `/dev/klog` Fix: Shutdown Supervisor 32-Bit State Mask + `elfldr`/`payload.elf` Teardown
- **Fixed `SceSystemStateMgrInfo` 32-Bit Mask (`vice_runner.c`):** Live FW `13.60` `/dev/klog` capture revealed `SceSystemStateMgrInfo` carries a high counter bit (`0x100000064` for `state=100` `SHUTDOWN_ON_GOING`) while `status=0x4080004` does not always set `0x200` at the start of reboot. Masking `(state & 0xffffffffULL) == 100` triggers teardown immediately — a full ~5 s before `sceUmdReboot(0)`.
- **Complete Daemon Teardown (`vice_runner.c`):** Added `"payload.elf"` (live process name of `vrr-on.elf` on FW `13.60`) to Phase 1 and `"elfldr"` to Phase 2 so zero non-`kstuff` homebrew daemons remain alive at `sceUmdReboot(0)`, while keeping `klogsrv` alive when `"dev_mode": true`.

## [0.7.0] — 2027-01-01
### Streamlined 4-Profile QSSR-First Architecture
- **Ultra-Clean 4-Icon Launcher (`app.js`, `style.css`, `http_server.c`, `profiles/`):** Replaced legacy `ViceFX` / `ViceTuner` profiles with 4 focused, lightweight QSSR-first modes (`grid-template-columns: repeat(4, 1fr)`):
  1. **`01_qssr_clean.txt` (`QSSR` — Default):** `ftpsrv` → `kstuff` → `vrr-on` → `leonida-ee` → `VI.QSSR` (45–56 FPS, 43–57 ms latency, ~4.1 MB total daemons).
  2. **`02_qssr_g29_wheel.txt` (`Conducción`):** Same QSSR + Leonida EE stack + `wheelpad.elf` (`ps5-g29-ffb v0.4.2`, 100% read-only GTA VI telemetry, `safe_mode=1`, cockpit `:26452`).
  3. **`03_qssr_leonida_mod.txt` (`QSSR Mod`):** QSSR + Leonida EE + `# @launch-now PPSA38500` → `ps5debug-NG` → `# @leonida` (`LeonidaLoader_v0.8.elf`), with `vmch_fan` now managing `≤70 °C` even on `@launch-now` non-ViceFX profiles.
  4. **`04_orbis_clean.txt` (`Orbis OS`):** Clean Orbis OS environment (`@no-auto-launch` + `pldmgr`) for other FPKG titles.
- **Page-Split Data Writes in `qssr_gfx_trim` (`vice_runner.c`):** Upgrades `fwAdvancedGraphicsSettings` writes (`BvhQuality`, `ShadowGrassShadows`, `ShadowAlphaShadowQuality`, `SsroSampleCount`, global `0xa919914`) to `ps5_proc_copyin_pages()` with `mdbg_copyin()` fallback so all 4 data fields apply cleanly (`data=1`) alongside `bvh_text=1`.

## [0.6.12] — 2027-01-01
### Automatic Event-Driven Reboot/Shutdown Supervisor + `kstuff-ng-p2k v1.06.5`
- **Orbis OS Power-Event Supervisor (`vice_runner.c`, `vmch_proc.h`):** Upgrades the lightweight single-`fork()` `vmch_fan` daemon to poll native `libkernel` power flags (`SceSystemStateMgrInfo == 100` / `SceSystemStateMgrStatus & (0x100 | 0x200)`) every 200 ms across all profiles (while excluding Rest Mode `0x400` / `0x200000`). The instant the user clicks *Restart* or *Turn Off* in PS5 UI, it automatically:
  1. Sends `SIGTERM` to `vrr-on` / `vrr-lfcd` first (up to 600 ms grace) so baseline VRR is restored and all GPU BAR `0xe0600000` DMAP accesses stop BEFORE Orbis powers down DCN 2.0.
  2. Stops non-`kstuff` homebrew daemons (`VI.QSSR`, `leonida-ee`, `ps5-vicefx`, `wheelpad`, `pldmgr`, `ftpsrv`, `klogsrv`, `ps5debug`) with `SIGTERM` → 400 ms → `SIGKILL` fallback while never touching `kstuff` or Orbis OS processes.
  3. Writes an `fsync()`ed audit line to `/data/vice_machine/last_shutdown.log`, calls `sync()` to flush UFS buffers to SSD, and exits cleanly (`_exit(0)`).
- **Pinned `kstuff-ng-p2k v1.06-p2k.5` (`payload_sources.json`, `payload_fetcher.c`):** Upgrades `kstuff.elf` (`525a4442...`) with entitlement-only DLC crash fixes and UELF unmount / Rest Mode resume hardening.

## [0.6.11] — 2027-01-01
### Opt-In Imperceptible 3D Trim for QSSR (`"qssr_gfx_trim": true`)
- **One-Shot QSSR 3D Graphics Trim (`vice_runner.c`, 0 Resident RAM):** When `"qssr_gfx_trim": true` in `config.json` and `VI.QSSR` is active on `PPSA38500 01.002.001` (with `0` overlap against `VI.QSSR` and `Leonida EE`), applies strictly byte-verified `BvhQuality = low` (12-byte match at RVA `0x3f7444f` + runtime global `0xa919914`) and canonical-pointer / 5-field sanity-checked `fwAdvancedGraphicsSettings` trims (`ShadowGrassShadows = low`, `ShadowAlphaShadowQuality = low`, `SsroSampleCount = 1`). Covered by ASan + UBSan unit tests.

## [0.6.10] — 2027-01-01
### Hotfix: Revert Double-Fork in `vmch_fan` (Fixes FW 13.60 KP on Non-ViceFX Profiles)
- **Single-`fork()` `vmch_fan` Watchdog (`vice_runner.c`):** Reverts `v0.6.9`'s `double-fork` + `waitpid()` back to the hardware-verified single `fork()` pattern (keeping the 15 s poll interval, clean `SIGTERM` shutdown, `Leonida ↔ VI.QSSR` sanitizer, and atomic sandbox PRX staging). Double-forking inside a `kstuff`-active `elfldr` child caused a kernel panic on Profile 04 (`Orbis OS`) and Profile 06 (`QSSR`).

## [0.6.9] — 2027-01-01
### QSSR + Leonida Stability Hardening & Leaner Fan Watchdog
- **Automatic `Leonida ↔ VI.QSSR` Conflict Sanitizer (`vice_runner.c`):** Before launching GTA VI with `VI.QSSR` active (cold boot or `ACTION:RESTART_GAME`), resets conflicting Leonida resolution/Pro keys (`1080p`, `720p`, PS5 Pro presets) to `0` atomically in `/data/leonida-ee/settings.txt` (zero writes when already clean) so `VI.QSSR`'s `le_conflict()` never silently disables QSSR on relaunch.
- **Atomic QSSR Sandbox PRX Staging (`vice_runner.c`):** `stage_qssr_prx_in_sandbox()` now skips redundant copies when the staged PRX already matches in size and writes via `.tmp` + atomic `rename()`, eliminating any truncated-PRX race window.
- **Double-Fork 15 s `vmch_fan` Watchdog (`vice_runner.c`):** Uses double-fork (zero zombie processes) and widens the `/dev/icc_fan` poll interval from 5 s to 15 s (3× fewer syscalls while keeping `≤70 °C` and clean `SIGTERM` shutdown).

## [0.6.8] — 2027-01-01
### QSSR + Leonida Enhanced Edition `v3.4.0` (`120 Hz` + Shared In-Game Menu)
- **Profile 06 Upgraded (`06_qssr_experimental.txt`):** Pairs `leonida-ee.elf` (`v3.4.0`, pinned SHA-256 `5994fbde...`) with `VI.QSSR.elf` (`b12`) for **120 Hz + 60/40 FPS**, shared **Settings → Display → Upscaling** QSSR controls, and native `LEONIDA`/`LEONIDA PLAY` tabs with zero `ps5debug-NG`, `ViceFX`, or `OnionHEN`.
- **Conflict-Free UDP Lock Guards (`vice_runner.c`):** Detects `leonida-ee` (`127.0.0.1:47991`) to skip overlapping XML patches automatically and detects `VI.QSSR` (`127.0.0.1:47992`) for guaranteed sandbox PRX staging.

## [0.6.7] — 2027-01-01
### Full Developer Mode (`klogsrv` + `--dev-mode on/off` + `--klog`)
- **Pinned `klogsrv.elf` (`ps5-payload-dev/klogsrv v0.9`, `:3232`):** Added to `payload_sources.json` + `payload_fetcher.c` and auto-launched alongside `pldmgr.elf` & `ps5debug-NG.elf` ONLY when `"dev_mode": true` (clean daily profiles keep `dev_mode: false`).
- **Companion CLI (`tools/vice-sync`):** Added `--dev-mode on|off` (1-command toggle in `/data/vice_machine/config.json`) and `--klog [SECONDS]` to capture live PS5 kernel logs over TCP `:3232`.

## [0.6.6] — 2027-01-01
### Clean-by-Default Launchers + Opt-In `dev_mode` & On-Demand `pldmgr`
- **`"dev_mode": false` (`profiles/config.json`, `vice_runner.c`):** Keeps all gaming profiles ultra-clean in stable daily use (zero idle `pldmgr` / `ps5debug-NG`). Flipping `"dev_mode": true` automatically injects `pldmgr.elf` and `ps5debug-NG.elf` (safely after ViceFX settles on `0x8f6b000`) on any profile without editing profile files.
- **Warm-Boot Guard `Lanzar pldmgr` (`ACTION:PLDMGR`):** Added a 1-click button in `app.js` / `autoloader.js` / `vice_runner.c` to launch Payload Manager (`:8084`) on demand during any active session without rebooting.

## [0.6.5] — 2027-01-01
### Real-Hardware Fixes: QSSR Sandbox PRX Staging (`0x80020002`) & XML `.text` Patching
- **Native QSSR Sandbox Bridge (`vice_runner.c`):** When `VI.QSSR` is active and `/data/VI-QSSR/libScePsmlMfsr2b.prx` (or `/data/QSSR/`) exists, automatically stages the PRX into `/mnt/sandbox/<TITLE_ID>_000/data/VI-QSSR/` right after `sceLncUtilLaunchApp()`, eliminating `rc 80020002` (`ENOENT`) inside GTA VI's sandbox with zero extra daemons and automatic tmpfs cleanup on game exit.
- **Page-Split `kernel_proc_copyin()` for `.text` XML Patches (`vice_runner.c`):** Switches `xml_patch` writes from `mdbg_copyin()` (which rejects read-only `.text` pages) to 4 KiB page-split `kernel_proc_copyin()` (guarded against the PS5 SDK `v0.42–v0.50` cross-page length bug) with `mdbg_copyout()` readback verification. Covered by ASan + UBSan unit tests.

## [0.6.4] — 2027-01-01
### Clean Orbis OS Reboot / Shutdown Stability (`FW 13.60`)
- **Pinned `kstuff-ng-p2k v1.06.4` (`payload_sources.json`, `payload_fetcher.c`):** Upgrades from stock `kstuff-ng v1.06` (which had a confirmed FW `13.60` crash/shutdown regression, `EchoStretch/kstuff-ng#166`) to `Pharaoh2k/kstuff-ng-p2k v1.06.4` with full PS5 shutdown/Rest Mode lifecycle fixes (`#95`, `#171`, `#172`) and faster `11.60–13.60` FPKG boot.
- **Clean `04_orbis_clean.txt` Profile:** Removed `ps5debug-NG.elf` kernel debug hooks from the clean Orbis OS profile (still available on demand via `pldmgr` or `ACTION:LEONIDA`), preventing Orbis OS reboot errors (`CE-108262-9` / storage repair).
- **Graceful `vmch_fan` Shutdown (`vice_runner.c`):** Added `SIGTERM`/`SIGINT` signal handling, 1 s wake slices, and `/dev/icc_fan` error bail-out (`_exit(0)`) so the fan watchdog exits immediately during PS5 reboot/shutdown.

## [0.6.3] — 2027-01-01
### Hotfix: Native XML Patcher `eboot.bin` Readiness Detection
- **Double-Fill `.text` Sentinel Check (`vice_runner.c`):** Fixed `xml_patch` timeout on real PS5 hardware where `0x400000` maps executable `.text` code rather than `\x7fELF`; replaced with double-fill (`0x5A`/`0xA5`) `mdbg_copyout` verification (also safely rejecting FW `>=14.00` locked execute-only pages) and widened `sceKernelGetAppInfo` buffer to `0x100` bytes. Covered by ASan + UBSan unit tests.

## [0.6.2] — 2027-01-01
### Integrated Experimental QSSR Profile (`06_qssr_experimental.txt`)
- **6th Minimalist Profile Tile (`QSSR · Exp · Base`):** Added `06_qssr_experimental.txt` directly to the WebKit launcher UI (`app.js`, 6-column monochrome `style.css`), zero-PC bootstrap (`http_server.c`, `Makefile`, `/data/VI-QSSR/settings.txt`), and pinned SHA-256 HTTPS payload sync (`VI.QSSR.elf` `b12`, `payload_sources.json` + `payload_fetcher.c`).
- **Strict Cave Isolation & Zero-Bloat Chain:** Profile `06` omits `ps5-vicefx.elf`/`vicetuner.elf` (preventing `0x8F6B000` cave collision) and idle `ps5debug-NG`/`pldmgr` daemons, while staying 100% compatible with `skip_hen: true` (`70 °C` fan watchdog + 1-shot XML game patcher) and `vrr-on.elf` (`lfc-takeover` + `lfc-even`). Requires user-supplied `libScePsmlMfsr2b.prx` in `/data/VI-QSSR/` (100% clean-room; no proprietary PRX included).

## [0.6.1] — 2027-01-01
### Silent Pop-Up Mode (`quiet_notify`)
- **Configurable Silent Progress Toasts (`vice_runner.c`, `profiles/config.json`):** Added `"quiet_notify": true` option to suppress Vice Machine informational PS5 pop-ups (`ejecutando...`, `listo`, `abriendo...`, `lanzado`, `reiniciando...`) while preserving critical error and Anti-Double-kstuff guard alerts (`vmch_notify_err`). Covered by ASan + UBSan unit tests.

## [0.6.0] — 2027-01-01
### Zero-Resident-RAM XML Patcher & Ultra-Lean Gaming Profiles
- **Native One-Shot XML Game Patcher (`vmch_xml_patch.h`, `vice_runner.c`):** When `OnionHEN` is skipped (`"skip_hen": true` in `config.json`), `vice_runner` now automatically reads enabled game patches from `/data/vice_machine/patches/` (or read-only fallback `/data/OnionHEN/patches/`), verifies Title ID (`sceKernelGetAppInfo`), `contentVersion` (`param.json`), and mapped ELF header (`0x400000`), applies verified byte writes via `mdbg_copyin` + readback right after game launch, and exits with **zero resident RAM or ShellUI hooks** (~4 s faster boot + 37 MB saved while keeping native `70 °C` fan control).
- **Lean Zero-Bloat Gaming Profiles (`01`, `02`, `03`, `05`):** Removed unused `pldmgr.elf` (`:8084`) from gaming profiles (`01`/`02`/`03`/`05`) and removed unused `ps5debug-NG.elf` (`:744`) from non-Leonida profiles (`01`/`02`/`05`), saving 1–2 s and eliminating idle resident daemons (`ACTION:LEONIDA` still auto-loads `ps5debug-NG.elf` on demand; `04_orbis_clean.txt` keeps the full Orbis OS management suite).
- **Expanded ASan + UBSan Coverage (`test_c_sanitizers.py`, `test_build.py`):** Added unit tests covering XML attribute/entity decoding, state toggle parsing, `AppVer` mismatch rejection, low-address guard, and lean profile invariants.

## [0.5.9] — 2027-01-01
### Stable Release: ASan+UBSan CI, Strict Buffer Safety & `ps5-g29-ffb v0.4.2`
- **Host ASan + UBSan C Unit Tests (`webkit-installer/tools/test_c_sanitizers.py`):** Added automated `-fsanitize=address,undefined -Wall -Wextra -Werror` test suite in `validate.yml` covering FIPS 180-4 SHA-256 vectors, filename/stem matching, JSON parsing, `@if-fw` BCD decoding, ViceFX status parsing, and `vmch_proc.h` `KERN_PROC_ALL` + `ENOMEM` retry lookup.
- **Buffer & Alignment Hardening (`payload_fetcher.c`, `vice_runner.c`, `vmch_proc.h`, `http_server.c`):** Eliminated all GCC `-Werror=format-truncation` path-formatting edges with explicit truncation checks and enlarged path buffers, replaced raw casts in `vmch_proc.h` with alignment-safe `memcpy`, bounded `matched_out` and `ROUTE_SYNC_PAYLOADS` response lengths, and enlarged `slot_val` (`VMCH_SLOT_LEN`) and `bad_crit` (`256`).
- **Pinned Ecosystem Sync:** Updated `wheelpad.elf` source & pinned SHA-256 to **[ps5-g29-ffb v0.4.2](https://github.com/ThePajaXD/ps5-g29-ffb/releases/tag/v0.4.2)** and refreshed `README.md` / `README.es.md` for `v0.5.9`.

## [0.5.8] — 2026-12-31
### Security, Stability & Ecosystem Hardening
- **Cryptographic SHA-256 verification in `payload_fetcher.c`:** Clean-room streaming FIPS 180-4 SHA-256 checks every on-console HTTPS download against pinned digests in `payload_sources.json` (`schema v2`); relaxed-CA retry is strictly gated on a valid pinned SHA-256, and `stem_matches_local()` now resolves `wheelpad*.elf` and generic stems in `/data/pldmgr/payloads/`.
- **Anti-Double-kstuff & Runner Hardening (`vmch_proc.h`, `vice_runner.c`):** Added `ENOMEM` retry loop on `KERN_PROC_ALL` sysctl, added `wheelpad` to warm-session process checks, ported pre-launch `70 °C` fan watchdog for non-ViceFX profiles and `GoodLoader`-aware auto-`ps5debug-NG` on `# @leonida`, hardened JSON parsing, and relaxed `ACTION:LEONIDA` live-status idle window (`120 s`).
- **WebKit & Profile Parity:** Paused launcher countdown & DualSense polling on `pagehide`/`visibilitychange`; enforced identical ViceFX Lite `@mkdir`/`@rmdir` sets across profiles `01`, `03`, `05` (adding `@rmdir ps5-fg-upscaler-fsr4full` & `ps5-fg-color-subtle`) and exact `payload_sources.json` ↔ `payload_fetcher.c` parity in `test_build.py`.
- **Upstream Bumps & Diagnostics:** Updated `kstuff-ng` (`v1.05 -> v1.06`, key-cleanup & Rest Mode fixes), `ps5-elfldr` (`v0.28 -> v0.28.1-8e1af35`), and `ps5-g29-ffb` (`v0.4.0 -> v0.4.1`), expanded `vice-sync --doctor` (`safe_mode=0` G29 alert, `lfc-even`, `last_action.log`, conflicting ViceFX flags, stock `ps5-vicefx` DM notice), and expanded CI C syntax checks to cover `vice_runner.c`, `payload_fetcher.c`, `http_server.c`, and `main.c`.

## [0.4.3] — 2026-12-27
### Fixes
- **Dual-signal `@wait-vicefx` & `ACTION:LEONIDA` readiness (`vice_runner.c`):** Detects ViceFX module completion via either fresh `/data/viceFx/ps5-fg-status.txt` (world active) OR fresh `/data/viceFx/ps5-framegen-logs/ps5-lsfg-ok.txt` (`module_start` finished claiming `0x8f6b000` even while GTA VI is still on the title/menu screen or after a retry launch), eliminating false 180 s timeouts that skipped `ps5debug-NG.elf` and `# @leonida`.
- **`ACTION:LEONIDA` auto-`ps5debug-NG` recovery:** Automatically loads `ps5debug-NG.elf` (+1 s settle) if port `:744` is closed before injecting Leonida.

## [0.4.2] — 2026-12-27
### Safety & Telemetry Polish
- **`ACTION:LEONIDA` ViceFX settle guard (`vice_runner.c`):** When a BigApp and `/data/viceFx/ps5-fg-auto.pid` are active but `ps5-fg-status.txt` is missing or stale (>30 s, e.g. right after `ACTION:RESTART_GAME` with `ps5-fg-nodbgwait`), waits up to 30 s for ViceFX to finish claiming `0x8f6b000` before injecting Leonida (0 ms delay when already live in-world).
- **`vice-sync --status` VRR telemetry:** Reports active `/data/ps5-vrr-unlock/` switches (`lfc-even`, `lfc-takeover`, `lfc-native`, `lfc-off`), `vrr-lfcd` version, and latest LFC pacing line from `/data/vrr-lfcd.txt`.
- Includes `2d287ab` + `49c49db` FSR4 Lite profile tuning (`lodbias-auto`, `rcas-low`, surgical 7-row `ps5-fg-game-graphics.txt`, `ps5-fg-nodbgwait`).

## [0.4.1] — 2026-12-27
### Fixes & FSR4 Lite Tuning
- **`ACTION:RESTART_GAME` BigApp detection fix (`vice_runner.c`):** Queries `sceSystemServiceGetAppIdOfRunningBigApp()` (with `sceLncUtilGetAppIdOfRunningBigApp()` fallback) *before* `dismiss_webkit_to_home()` so suspended GTA VI instances are reliably killed and cleanly relaunched.
- **FSR4 Lite `fg=0` profile optimization (`profiles/01`, `03`, `base-fsr4.json`):** Enables `ps5-fg-fsr4-skip-taa`, `ps5-fg-nouimask`, `ps5-fg-f4t-off`, `ps5-fsr4-nots`, and `ps5-fg-norstat`, and removes unused/flicker-prone `ps5-fg-tclight`, `ps5-fg-fsr3`, and `ps5-fg-huddetect`.
- **`vice-sync --status`:** Only evaluates `baseline_ok` on cold-boot logs (`null` for warm `ACTION:*` runs) and includes `ps5-fsr4-*` flags in `vicefx_flags`.

## [0.4.0] — 2026-12-27
### Stability, Warm-Boot & DX
- **Native Pre-flight ELF Validation & `fsync` Batching (`vice_runner.c`):** Validates profile ELFs before launching `ftpsrv`/`kstuff` — aborts immediately if a critical ELF (`ftpsrv.elf`, `kstuff*.elf`, `OnionHEN.elf`) is missing or corrupt, and gracefully skips missing optional ELFs while keeping `fsync()` reserved for critical checkpoints (~70% fewer synchronous SSD flushes on boot).
- **Warm-Boot Guard `ACTION:RESTART_GAME`:** Dedicated **"Reiniciar GTA VI"** button in the Warm-Boot Guard menu (`app.js` / `autoloader.js` / `vice_runner.c`) that cleanly closes any running BigApp via `sceSystemServiceGetAppIdOfRunningBigApp()` + `sceSystemServiceKillApp()`, waits for clean exit, and relaunches `PPSA38500` without touching `kstuff`/`OnionHEN`.
- **Dynamic Leonida Resolution (`# @leonida`):** Configurable `"leonida_elf"` in `config.json` with automatic fallback to the newest `LeonidaLoader*.elf` in `/data/vice_machine/payloads/` (used by both profile `03` and `ACTION:LEONIDA`; zero hardcoded filenames in C/JS).
- **Unified Firmware Cap Placeholder:** `[[MAX_FW_PLACEHOLDER]]` sourced directly from `VMCH_MAX_CACHE_FW` in `vicemachine.h` into `pointer/index.html` and `installer/installer.js`.
- **`vice-sync --install-pldmgr` & Enriched `--status`:** 1-command PS5 Payload Manager deployment (GitHub release or local `.elf`, mandatory SHA-256 read-back verification, previous `.elf` preserved for rollback) plus live `vicefx_flags`, conflict warnings, and parsed `boot_metrics` vs baseline.

## [0.3.2] — 2026-12-27
### Stability & Optimization
- **Cold-boot WebKit OOM mitigation:** `autoloader.js` now loads and runs `relapse.js` first, frees the exploit string, and only then fetches `autoload.js` and `vice-runner.elf`; `app.js` exposes `patchRunnerSlot` directly (no extra `Response` copy), lowers DualSense polling from `rAF` 60/120 Hz to 20 Hz `setInterval`, trims `MutationObserver`, and `gen_icons.py`/`Makefile` bundle a true `128×128` `brand-icon.png` (~16× less RGBA RAM).
- **Native runner & installer hardening:** Shared `vmch_proc.h` (`KERN_PROC_ALL` helper), wildcard `kstuff*.elf` guards, expanded warm-session process detection (`ps5debug`/`vicetuner`/`vicefx`), strict `auto_launch_title` validation, flexible `v=1` token parsing + non-zero exit code on `@wait-vicefx` timeout, `GetInitialUser` fallback, bounded installer `SIGKILL` loop, no wildcard CORS on mutating routes, `/logs` thread-pool reservation, and parameterized `VMCH_MAX_CACHE_FW`.
- **`vice-sync` upgrades:** Added `--discover` (`:2121` parallel `/24` scan + `~/.vice-machine/last_host` cache), `--verify-upload` (SHA-256 read-back + mandatory `SIZE` verification), strict FTP transport error propagation during backup, `list_dir` caching, and dynamic preset discovery.
- **CI automation:** Pinned PS5 Payload SDK (`v0.50` + SHA-256) with `actions/cache`, added `tools/test_vice_sync.py` + `tools/update_pldmgr_manifest.py` checks, and automatic `pldmgr/payloads.json` updates on stable `v*` release tags.

## [0.3.1] — 2026-12-26
### Fixed & Added
- **`# @launch-now` and `# @wait-vicefx` profile directives** in `vice_runner.c`: launches GTA VI (`PPSA38500`) *before* `ps5debug-NG.elf` and `LeonidaLoader_v0.7.1.elf`, eliminating both the 25-second port-744 delay and the `0x8f6b000` code-padding collision so ViceFX + Leonida load cleanly on the first boot.
- Restored `ps5-fg-upscaler-taa` alongside `ps5-fg-upscaler-fsr4` in profiles `01`/`03` and presets so FSR4 auto-engages on boot.
- Added `pldmgr/payloads.json` custom repository manifest for 1-click updates directly from PS5 Payload Manager (`itsPLK/pldmgr`).

## [0.3.0] — 2026-12-26
### Highlights (First Stable Release)
- Switched ViceFX menu shortcut in profiles & presets to `ps5-fg-menukey-hold` (**hold `L1 + R1 + Touchpad` 1 s**) to avoid conflicts with GTA VI's in-game Focus (`L3+R3`).
- Low-RAM WebKit startup: defers payload script fetches until after profile selection, trims DOM log buffer (`20` lines), supports lightweight `128×128` `/data/vice_machine/brand-icon.png` (`64 KiB` RGBA) cached offline at `/brand-icon.png`, and uses a 4-thread HTTP installer pool.
- Instant WebKit dismissal to Home Screen (`~17 ms`) via `libSceShellUIUtil.sprx` (`pshomeui:navigateToHome?bootCondition=psButton`) once profile handoff or install completes.
- Fully interactive Warm-Boot Guard (`ACTION:LEONIDA` / `ACTION:LAUNCH_GAME`) via `webkit-installer/payloads/autoloader.js`, working whether `elfldr` (`:9021`) is open or closed.
- Configurable DualSense countdown (`L2`/`R2`: `1s / 2s / 3s / Manual`, default `2s`), left analog stick navigation, `150 ms` EOF poll drain, and `0 s` post-chain launch delay.

## [0.2.0-beta.1 .. beta.11] — 2026-12-25
- Native `vice_runner.elf` with 64 KiB static chunked ELF streaming (zero large `malloc()`, handles 37+ MB ELFs in `<600 ms`), non-blocking `:9021` connect with timeouts/retries/`SHUT_WR` drain, RAM-only `sysctl` anti-double-kstuff guard, and flushed/fsynced `/data/vice_machine/last_run.log`.
- Declarative `# @mkdir` / `# @rmdir` / `# @launch` / `# @no-auto-launch` profile directives with strict path whitelisting.
- Monochrome minimal UI + custom `/data/vice_machine/icon0.png` support via `libSceAppInstUtil`.
- Companion `tools/vice-sync` CLI with FTP `LIST` compatibility (`ftpsrv.elf`), SHA-256 manifests, smart backup/rollback, opt-in presets, `--logs`, and `--status`.
- Automated GitHub Actions PS5 Payload SDK builds, validation, and Releases.
