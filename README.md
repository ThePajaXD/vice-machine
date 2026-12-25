# Vice Machine (Beta)

> **Español:** Ver [README.es.md](README.es.md)

Dedicated, standalone offline PS5 WebKit Home Screen launcher and profile kit for **GTA VI**, built in the same clean architecture as [PS Machine (`PMCH00001`)](https://github.com/ThePajaXD/ps-machine).

- **Title ID:** `VMCH00001`
- **Local AppCache Port:** `:18184`
- **Isolated PS5 Data Dir:** `/data/vice_machine/`
- **Target Firmware:** PS5 `3.00–13.60` (WebKit offline AppCache)
- **Author:** `@ThePajaXD`
- **License:** MIT

## Highlights

- **Zero collision** with `WKAL00001` (`:18181`), `LITE00001` (`:18182`), `PMCH00001` (`:18183`), or `/data/ps5_autoloader/`.
- **1-click boot with ~3 s countdown** to your default profile, plus **DualSense profile switching** before injection.
- **Externalized payloads** in `/data/vice_machine/payloads/` and editable profile files in `/data/vice_machine/profiles/` — update payloads without reinstalling the WebKit app.
- **Anti-double-kstuff guard:** detects an already-jailbroken session, blocks `kstuff`/`OnionHEN` re-injection, and exposes safe on-demand actions (`Launch Leonida only` / `Open GTA VI`).
- **Companion PC/Mac sync tool (`vice-sync`):** SHA-256 verification, automatic backup & rollback, and opt-in `--apply-preset` (`base-fsr4`, `base-40fps`, `pro-quality`) that preserves existing configs by default.

## Status

**Beta (Specification & Scaffolding)** — See [docs/SPEC.md](docs/SPEC.md) for the complete architecture, profile layout, safety guards, and CI build specification.

## Legal & Clean-Room Policy

This repository contains only original source code, build tooling, scripts, and documentation. No proprietary firmware, Sony files, or third-party exploit/payload binaries are committed here.
