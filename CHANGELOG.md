# Changelog

All notable changes to **Vice Machine (`VMCH00001`)** are documented in this file.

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
