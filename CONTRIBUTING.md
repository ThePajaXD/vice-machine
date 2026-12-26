# Contributing to Vice Machine (`VMCH00001`)

Thanks for helping improve **Vice Machine**! Please follow these guidelines to keep the repository clean, legal, and rock-solid on PS5 (`3.00–13.60`).

## Clean-Room Policy (Mandatory)
- **Never commit** proprietary firmware, Sony files, exploits, or third-party `.elf`/`.bin`/`.pkg`/`.dat`/`.zip` binaries.
- External payloads live strictly on the console under `/data/vice_machine/payloads/` (or are fetched at CI build time via `webkit-installer/tools/download_deps.sh` with SHA-256 verification).
- Keep full isolation: **never** touch `/data/ps5_autoloader/`, `WKAL00001` (`:18181`), `LITE00001` (`:18182`), or `PMCH00001` (`:18183`).

## Local Validation Before Opening a PR
```bash
# 1. WebKit isolation, version sync & Python checks
make -C webkit-installer test

# 2. Companion CLI tests (offline mock FTP, SHA-256, presets, --logs, --status)
python3 tools/test_vice_sync.py

# 3. JavaScript syntax checks
node --check webkit-installer/frontend/launcher/app.js
node --check webkit-installer/frontend/installer/installer.js
node --check webkit-installer/frontend/host/app.js
```

## Versioning & Releases
- Keep `webkit-installer/VERSION` and `VMCH_VERSION` in `webkit-installer/include/vicemachine.h` in sync (`test_build.py` enforces this).
- Pushing an annotated `v*` tag triggers GitHub Actions to compile `ViceMachine_WebKit.elf`, build `vice-machine-webkit-host.py`, generate `SHA256SUMS.txt`, and publish a GitHub Release automatically.
