# Vice Machine

> **English:** See [README.md](README.md)

Lanzador offline dedicado en el menú principal de PS5 (WebKit AppCache) y kit de perfiles para **GTA VI (`PPSA38500`)** — instalable en **1 clic desde Payload Manager (`pldmgr`)** sin necesidad de PC.

- **Title ID:** `VMCH00001`
- **Puerto AppCache local:** `:18184` (aislado de `:18181`–`:18183`)
- **Directorio aislado en PS5:** `/data/vice_machine/` (nunca toca `/data/ps5_autoloader/`)
- **Firmware objetivo:** PS5 `3.00–13.60` (probado en PS5 Base `CFI-1215A`, FW `13.60`)
- **Autor:** `@ThePajaXD` · **Licencia:** MIT (100% clean-room, cero binarios de terceros en git)

## Instalación en 1 clic (sin PC)

1. En **PS5 Payload Manager (`pldmgr`)**, agrega esta URL en **Custom Repositories**:
   ```text
   https://raw.githubusercontent.com/ThePajaXD/vice-machine/main/pldmgr/payloads.json
   ```
2. Instala y ejecuta **`ViceMachine_WebKit_v0.6.2.elf`** una vez (o usa `vice-machine-webkit-host.py` desde PC).
3. En la primera instalación, Vice Machine hace todo automáticamente:
   - Crea `/data/vice_machine/` (`config.json`, `payload_sources.json` y los 5 perfiles), `/data/viceFx/ps5-fg-game-graphics.txt` (7 filas quirúrgicas para PS5 Base `1080p→1440p`) y `/data/ps5-vrr-unlock/lfc-takeover` sin sobrescribir archivos existentes.
   - Reutiliza cualquier payload que ya tengas en `/data/pldmgr/payloads/` (solo lectura) y descarga solo los ELFs base faltantes (`ftpsrv`, `kstuff`, `OnionHEN`, `vrr-on`, `ps5-vicefx`, `ps5debug-NG`, `pldmgr`, `vicetuner` y `wheelpad.elf` de `ps5-g29-ffb`) por HTTPS nativo de PS5 (`libSceHttp2`; si estás offline continúa sin fallar).
   - Registra el ícono **Vice Machine** (`VMCH00001`) en el Home Screen y cierra el navegador automáticamente.

> **Opcional:** El perfil 3 (`FSR4 + Leonida`) detecta automáticamente `LeonidaLoader*.elf` en `/data/vice_machine/payloads/` o `/data/pldmgr/payloads/`. Si Leonida no está instalado, lo omite sin error y lanza GTA VI con ViceFX FSR4 Lite igualmente.

## 6 Perfiles Minimalistas

| # | Perfil | Descripción |
| --- | --- | --- |
| 1 | **FSR4 Lite** *(Default)* | `ViceFX FSR4-SOLIZ LITE` (`1080p→1440p`, `120 Hz`, `fg=0`, `skip-taa`, `lodbias-auto`, `rcas-low`, `Anti-Lag v3`, `gamegfx` 7 filas) + VRR → GTA VI |
| 2 | **40 FPS** | `ViceTuner` (`1664×936`, `40 FPS`, `120 Hz LFC`, `fg=0`) + VRR → GTA VI |
| 3 | **Leonida** | `ViceFX FSR4 Lite` + espera `@wait-vicefx` + `@leonida` auto-detectado → GTA VI |
| 4 | **Orbis OS** | Entorno limpio (`ftpsrv` → `kstuff` → `OnionHEN` → `ps5debug-NG` → `vrr-on` → `pldmgr`), vuelve al Home |
| 5 | **Conducción (G29 FFB)** | `ViceFX FSR4 Lite` + VRR + **[ps5-g29-ffb](https://github.com/ThePajaXD/ps5-g29-ffb)** (`wheelpad.elf`: Force Feedback nativo 100 Hz, telemetría 6-DOF 24 clases GTA VI, `safe_mode` 24V 3A, prioridad DualSense a pie, embrague freno de mano `R1` y cockpit web `:26452`) → GTA VI |
| 6 | **QSSR *(Experimental)*** | `VI.QSSR` (`1080p→1440p`, aislado de ViceFX para evitar colisión en `0x8F6B000`) + VRR + parches XML one-shot → GTA VI *(requiere tu propio `libScePsmlMfsr2b.prx` en `/data/VI-QSSR/`)* |

## Ecosistema Vice Machine (Proyecto Principal)

**Vice Machine** es el proyecto principal del ecosistema GTA VI en PS5 e integra automáticamente sus módulos oficiales:

| Repositorio | Rol en el Ecosistema |
| --- | --- |
| **[ThePajaXD/vice-machine](https://github.com/ThePajaXD/vice-machine)** | **Proyecto Principal (Hub)** — Lanzador offline WebKit (`VMCH00001`), perfiles `01`–`05`, descarga sin PC y CLI `tools/vice-sync` |
| **[ThePajaXD/ps5-g29-ffb](https://github.com/ThePajaXD/ps5-g29-ffb)** | **Módulo Oficial de Conducción / FFB** — Logitech G29 Force Feedback 100 Hz, telemetría GTA VI 24 clases, embrague `R1` y panel web `:26452` (Perfil `05`) |
| **[ThePajaXD/ps5-freesync-vrr-unlock](https://github.com/ThePajaXD/ps5-freesync-vrr-unlock)** | **Módulo VRR / FreeSync LFC** — Estabilizador FreeSync HDMI 2.0(b) (`vrr-on.elf`) usado en los perfiles `01`–`05` |

## Novedades destacadas (`v0.6.2`)

- **Mini-patcher XML nativo (0 RAM residente) y perfiles ultra livianos:** con `"skip_hen": true` en `config.json`, `vice_runner` omite `OnionHEN` (~37 MB / `!3000 ms`), mantiene el ventilador nativo a `70 °C` y aplica tus parches XML activos (validando Title ID + `AppVer` + lectura de verificación vía `mdbg_copyin`) en `< 50 ms` y sale; los perfiles de juego (`01`/`02`/`05`) también eliminan `ps5debug-NG`/`pldmgr` ociosos (`04 Orbis OS` conserva la suite completa y `ACTION:LEONIDA` carga `ps5debug-NG` bajo demanda).

- **UI minimalista de 5 íconos monocromáticos:** incluye modo dedicado **Conducción (`G29 · FFB`)** en SVG inline puro (cero PNG, cero transiciones CSS, mando a `10 Hz` detenido al lanzar y log DOM máx `8` líneas).
- **Setup sin PC + resolución automática en `/data/pldmgr/`:** plantillas embebidas + fallback de solo lectura a `/data/pldmgr/payloads/{local,*,repo}` + descarga HTTPS nativa (`libSceHttp2`) solo de los ELFs que falten.
- **Arranque sin colisiones para GTA VI:** `# @launch-now` + doble señal `# @wait-vicefx 180` (`ps5-fg-status.txt` o `ps5-lsfg-ok.txt`) para que ViceFX tome `0x8f6b000` antes de inyectar `ps5debug-NG` y `LeonidaLoader` (~50–52 s en frío, `0` errores, cierre WebKit en `14 ms`).
- **Guardia anti-doble-kstuff en RAM:** detecta sesiones activas vía `KERN_PROC_ALL` / `:2121`, bloquea re-inyección de `kstuff`/`OnionHEN` y ofrece acciones seguras (`Lanzar Leonida`, `Abrir GTA VI`, `Reiniciar GTA VI`).
- **CLI acompañante (`tools/vice-sync`):** Python stdlib con `--discover`, `--doctor`, `--status`, `--logs`, `--install-pldmgr`, verificación SHA-256, backup/rollback automático y presets opt-in.

## Uso rápido (`tools/vice-sync`)

```bash
# Descubrir la PS5 en la red y auditar payloads, delays FW 13.60, VRR y ViceFX
./tools/vice-sync --discover --doctor

# Ver telemetría en vivo de ViceFX, tiempos de arranque y versión en pldmgr
./tools/vice-sync --discover --status

# Actualizar ViceMachine_WebKit.elf en pldmgr en 1 comando (con lectura SHA-256)
./tools/vice-sync --discover --install-pldmgr latest

# Sincronizar perfiles y payloads verificados por SHA-256 (con backup previo)
./tools/vice-sync --discover --payloads-dir ./payloads-locales --verify-upload

# Restaurar último backup o leer /data/vice_machine/last_run.log
./tools/vice-sync --discover --rollback latest
./tools/vice-sync --discover --logs
```

## Política Clean-Room

Este repositorio solo contiene código fuente original, scripts y documentación. Nunca se suben binarios propietarios, firmware, exploits ni payloads de terceros.
