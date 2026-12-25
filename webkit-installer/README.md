# Vice Machine WebKit App (`VMCH00001`) — Beta

Aplicación WebKit offline (**Beta**, por `@ThePajaXD`, licencia MIT) para PS5 (FW `3.00–13.60`), dedicada a perfiles de arranque para GTA VI (`PPSA38500`) desde `/data/vice_machine/`, aislada en el puerto `18184` y Title ID `VMCH00001`.

## Aislamiento
- **Title ID:** `VMCH00001` (`Vice Machine` en `en-US`, `es-419`, `es-ES`).
- **Puerto AppCache / HTTP:** `18184` (`http://127.0.0.1:18184/app/index.html`).
- **Sin colisión** con `WKAL00001` (`:18181`), `LITE00001` (`:18182`) ni `PMCH00001` (`:18183`).
- **Datos en consola:** `/data/vice_machine/` (nunca lee ni modifica `/data/ps5_autoloader/`).
- **Protección de caché compartida:** `/clear-webkit-data` exige `?confirm=all-webkit-apps`.

## Comandos de Build y Verificación
- `make test` — valida aislamiento (`VMCH00001`, `:18184`, `/data/vice_machine`) y sintaxis Python.
- `make version` — genera `include/vicemachine_version.h` y `assets/param.json`.
- `make icons` — renderiza `assets/icon0.png` y `assets/icon.ico` desde el diseño Vice City.
- `make deps && make all && make host` — descarga dependencias fijadas (en `build/`, gitignored) y compila `installer.elf` y `vice-machine-webkit-host.py` (requiere `PS5_PAYLOAD_SDK`).
