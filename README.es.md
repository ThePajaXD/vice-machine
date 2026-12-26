# Vice Machine (Beta)

> **English:** See [README.md](README.md)

Aplicación dedicada, offline y standalone en la Home Screen de PS5 (WebKit AppCache) para lanzar **GTA VI (`PPSA38500`)** con perfiles y payloads aislados, basada en la misma arquitectura limpia de [PS Machine (`PMCH00001`)](https://github.com/ThePajaXD/ps-machine).

- **Title ID:** `VMCH00001`
- **Puerto AppCache local:** `:18184`
- **Directorio aislado en PS5:** `/data/vice_machine/`
- **Firmware objetivo:** PS5 `3.00–13.60` (WebKit offline)
- **Autor:** `@ThePajaXD`
- **Licencia:** MIT

## Características principales

- **Cero colisión** con `WKAL00001` (`:18181`), `LITE00001` (`:18182`), `PMCH00001` (`:18183`) ni `/data/ps5_autoloader/`.
- **Inicio en 1 clic con cuenta regresiva (~3 s)** hacia el perfil por defecto y **selector de perfiles con DualSense** (`D-Pad`/`L1-R1`/`X`/`O`/`△`) antes de inyectar.
- **Payloads externos** en `/data/vice_machine/payloads/` y perfiles editables en `/data/vice_machine/profiles/` — actualizable por FTP/script sin reinstalar la app WebKit.
- **Guardia anti-doble-kstuff:** si la PS5 ya tiene sesión activa, bloquea `kstuff`/`OnionHEN` y muestra acciones seguras (`Lanzar solo Leonida` / `Abrir GTA VI PPSA38500`).
- **Herramienta PC/Mac (`tools/vice-sync`):** verificación SHA-256, backup/rollback automático y `--apply-preset` opt-in (`base-fsr4`, `base-40fps`, `pro-quality`) sin sobrescribir configuraciones por defecto.

## Estructura del repositorio

- `webkit-installer/` — Instalador nativo PS5 (`VMCH00001`, `:18184`), UI monocromática minimalista offline, `vice_runner.elf` con streaming en chunks de 64 KiB y herramientas de build.
- `profiles/` — `config.json` por defecto y cadenas de perfiles editables sin FG (`01_vicefx_fsr4_lite.txt`, `02_vicetuner_40fps.txt`, `03_vicefx_leonida.txt`, `04_orbis_clean.txt`).
- `tools/vice-sync` — CLI Python (solo librería estándar) para sync FTP, manifiesto SHA-256, backups, rollback y presets opt-in (`tools/presets/`).
- `.github/workflows/` — Validación automática y builds CI (`ViceMachine_WebKit.elf`, `vice-machine-webkit-host.py`, `SHA256SUMS.txt`).
- `docs/SPEC.md` — Especificación de diseño completa.

## Uso rápido (`vice-sync`)

```bash
# Listar presets opt-in disponibles
./tools/vice-sync --list-presets

# Simular sincronización de perfiles y payloads verificados por SHA-256
./tools/vice-sync --host <IP_PS5> --payloads-dir ./payloads-locales --dry-run

# Sincronizar con backup automático previo (preserva configs existentes)
./tools/vice-sync --host <IP_PS5> --payloads-dir ./payloads-locales

# Restaurar el último snapshot guardado
./tools/vice-sync --host <IP_PS5> --rollback latest

# Leer log del último arranque (/data/vice_machine/last_run.log)
./tools/vice-sync --host <IP_PS5> --logs

# Ver telemetría en vivo de ViceFX (FPS/GPU/fg=0), último arranque y versión pldmgr
./tools/vice-sync --host <IP_PS5> --status
```

## Repositorio para Payload Manager (`pldmgr`)

Añade esta URL en **PS5 Payload Manager (`pldmgr`)** para instalar o actualizar `ViceMachine_WebKit.elf` en 1 clic directo desde la consola:

```text
https://raw.githubusercontent.com/ThePajaXD/vice-machine/main/pldmgr/payloads.json
```

## Estado

**v0.3.1 (Estable)** — Launcher WebKit optimizado en RAM con logo `/brand-icon.png` cacheado offline (`128×128`), cuenta regresiva configurable con `L2`/`R2` (`1s/2s/3s/Manual`, default `2s`), control D-Pad + stick izquierdo, 4 perfiles 120 Hz sin FG (`# @mkdir`/`# @rmdir`/`# @launch-now`/`# @wait-vicefx`: ViceFX carga primero en `0x8f6b000` sin espera de 25 s ni choque y luego inyecta `ps5debug-NG` + `LeonidaLoader`, menú ViceFX en `L1+R1+Touchpad`), streaming de ELFs en 64 KiB, cierre inmediato de WebKit hacia Home (`libSceShellUIUtil`), guardia en caliente 100% operativa, `/data/vice_machine/last_run.log` + `vice-sync --logs`/`--status` y GitHub Releases automáticos. Ver [docs/SPEC.md](docs/SPEC.md).

## Política Clean-Room

Este repositorio solo contiene código fuente original, scripts y documentación. Nunca se suben binarios propietarios, firmware, exploits ni payloads de terceros.
