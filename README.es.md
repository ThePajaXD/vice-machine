# Vice Machine (Beta)

> **English:** See [README.md](README.md)

Aplicación dedicada, offline y standalone en la Home Screen de PS5 (WebKit AppCache) para lanzar **GTA VI** con perfiles y payloads aislados, basada en la misma arquitectura limpia de [PS Machine (`PMCH00001`)](https://github.com/ThePajaXD/ps-machine).

- **Title ID:** `VMCH00001`
- **Puerto AppCache local:** `:18184`
- **Directorio aislado en PS5:** `/data/vice_machine/`
- **Firmware objetivo:** PS5 `3.00–13.60` (WebKit offline)
- **Autor:** `@ThePajaXD`
- **Licencia:** MIT

## Características principales

- **Cero colisión** con `WKAL00001` (`:18181`), `LITE00001` (`:18182`), `PMCH00001` (`:18183`) ni `/data/ps5_autoloader/`.
- **Inicio en 1 clic con cuenta regresiva (~3 s)** hacia el perfil por defecto y **selector de perfiles con DualSense** antes de inyectar.
- **Payloads externos** en `/data/vice_machine/payloads/` y perfiles editables en `/data/vice_machine/profiles/` — actualizable por FTP/script sin reinstalar la app WebKit.
- **Guardia anti-doble-kstuff:** si la PS5 ya tiene jailbreak activo, bloquea `kstuff`/`OnionHEN` y muestra botones seguros (`Lanzar solo Leonida` / `Abrir GTA VI`).
- **Herramienta PC/Mac (`vice-sync`):** verificación SHA-256, backup/rollback automático y `--apply-preset` opt-in (`base-fsr4`, `base-40fps`, `pro-quality`) sin sobrescribir configuraciones por defecto.

## Estado

**Beta (Especificación y estructura inicial)** — Revisa [docs/SPEC.md](docs/SPEC.md) para el diseño completo de arquitectura, perfiles, protecciones y CI.

## Política Clean-Room

Este repositorio solo contiene código fuente original, scripts y documentación. Nunca se suben binarios propietarios, firmware, exploits ni payloads de terceros.
