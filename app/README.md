# MuseFM — App (Fase 1: spike BLE GATT Muse 2 ⇄ FM-1)

App de la Fase 1/2 sobre `fm1-base`: el FM-1 (central BLE, stack propio) escanea la Muse 2
(`0xFE8D` / nombre `Muse-...`), se conecta, se suscribe a Control, TP9, AF7, AF8, TP10,
Acelerómetro y PPG (ambient/infrared/red), envía `h\n` → `p51\n` (preset por defecto:
EEG + ACC + PPG; `p21` sin PPG descomentando/quitando `MUSE_PRESET_51`) → `s\n` → `d\n`, y
muestra en la TFT las señales, bandas EEG, parpadeos, inclinación y BPM mientras suena un
tono FM continuo en punto fijo (`440 Hz`).

## Paleta de pantalla

Fondo blanco `#FFFFFF`; texto principal `#0D1B3E`; acentos `#00D2FF` (valores/trazas),
`#8A2BE2` (secundario/alpha/ACC/EOG) y `#E024C2` (alertas/parpadeo/contacto bajo/mute).
El splash de arranque conserva los colores de `images/screen.png`.

## Archivos

| Archivo | Qué hace |
| --- | --- |
| `fm1.toml` | `ble = true`, `ble_stack = "own"`, `ble_central = true`, `toolchain = "open"`, sin `bt_audio` |
| `app.h` | Configuración: `BLE_MUSE_CLIENT 1` (activa `bt/ble/ble_muse_gattc.c` y el escaneo Muse), `MUSE_PRESET_51` opcional |
| `app.c` | Escaneo/conexión, lectura de `plat_muse_pop`, parser (`core/muse_protocol`), UI TFT y tono FM |
| `sine_q15.h` | Tabla seno Q15 de 257 entradas e incrementos de fase para 440/880 Hz |
| `tests/basic.txt` | Prueba en el simulador host (conexión, paquetes sintéticos, audio, pausa/reanudación con REC) |
| `tools/flash.py` | Build (toolchain open) y flasheo USB con `mido`/`python-rtmidi` |
| `words.tsv` | Palabras para el lector de pantalla |
| `splash_img.h` | Boot splash generado desde `images/screen.png` (240×240, 256 colores, RLE) vía `APP_SPLASH` |
| `../core/dsp/` | Fase 2: biquads EEG, detector EOG y acelerómetro en punto fijo (ver `docs/DSP.md`) |
| `../core/gen_engine/` | Fase 3: escalas, voces FM, modos Ambient/Melodic/Groove, calibración y delay (ver `docs/ENGINE.md`) |
| `settings` (`OBJ_SETTINGS`) | Fase 5: modo, escala, root, umbral EOG y baseline `base[5]` persistentes (ver `docs/CALIBRATION.md`) |

## Compilar

Desde `MuseFM/firmware/fm1-base`:

```sh
FM1B_OPEN_TC="$PWD/.toolchain/open/pi32v2-llvm-23.1.7-3-macos-arm64/bin" \
  ../../.venv-build/bin/python tools/build.py ../../app
```

> En este Mac el toolchain usa un venv x86_64 (`.venv-build`, con Pillow + raqm) y el MIDI USB un
> venv nativo arm64 (`.venv-arm64`, con `mido` + `python-rtmidi`). `tools/flash.py` elige cada uno solo.

Salida: `MuseFM/app/build/musefm.fwsc` (identidad `FM-1_1200`).

Simulador host:

```sh
../../.venv-build/bin/python tools/build.py ../../app --host
../../app/build/host/musefm_host ../../app/tests/basic.txt ../../app/build/host
../../app/build/host/musefm_host ../../app/tests/splash.txt ../../app/build/host   # boot splash
```

Tests de DSP portable:

```sh
../../core/dsp/tests/run.sh
../../core/gen_engine/tests/run.sh
```

Build de release v1.0:

```sh
FM1B_OPEN_TC="$PWD/.toolchain/open/pi32v2-llvm-23.1.7-3-macos-arm64/bin" \
  ../../.venv-build/bin/python tools/build.py ../../app --release 1.0
```

Genera `app/build/musefm-1.0.fwsc` (identidad `FM-1_12010000`), `app/build/firmware.json`
y `MuseFM/firmware.json`. La captura de `firmware.json` es `docs/img/home.png`.
`repo`/`install` en `fm1.toml` conservan fm1-base como placeholder hasta publicar el repo
propio de MuseFM.

## Flashear por USB

```sh
../../.venv-arm64/bin/python ../../app/tools/flash.py --build
```

`flash.py` construye con `.venv-build`, comprueba `mido`/`python-rtmidi` en `.venv-arm64` (y si lo
llamas con otro intérprete se re-ejecuta en el venv arm64). Para instalar dependencias en un venv
nuevo: `.venv-arm64/bin/python ../../app/tools/flash.py --install-deps`.

Opciones: `--port FM-1`, `--yes`, `--info`, `--classic`. El script reutiliza
`fm1-base/tools/fm1_install.py` (el mismo protocolo que el Web Installer de Chrome/Edge).
Para el Web Installer: `python3 app/tools/flash.py --web`.

## Validación en hardware

1. Al encender se muestra la imagen de inicio `images/screen.png` durante ~2–3 s (splash
   retenido 2,2 s tras `app_ui_init`) y después la **HOME** visual.
2. **HOME**: arriba `Mode: <AMBIENT/MELODIC/GROOVE>` a la izquierda y `MuseFM` a la derecha;
   cuatro cuadrantes:
   - EEG: ondas en vivo de Delta, Theta, Alpha, Beta y Gamma.
   - ACC: valores X/Y/Z con flechas de dirección.
   - BLINK: icono de ojo; se cierra en magenta con cada parpadeo consciente.
   - Corazón + `BPM` en grande.
3. `PLAY` recorre tres páginas: **HOME** → **DSP** (modo/escala, bandas en µV, alpha por
   canal, inclinación, EOG, sacudidas, `BPM SYNC`) → **SETUP** (calidad de contacto por
   canal, umbral de parpadeo, mute, calibración y ayuda de controles).
   - `ALGO`: cambia el modo generativo (AMBIENT → MELODIC → GROOVE).
   - `PRESET`: cambia la escala.
   - `SELECT`: ajusta la sensibilidad del parpadeo (umbral EOG, en pasos de ~6 µV).
   - `SEL`: alterna mute/sonido.
   - `EDIT`: reinicia la calibración de 6 s.
   - `SAVE`: guarda inmediatamente modo/escala/umbral/baseline; los cambios también se
     autoguardan 1,5 s después de dejar de girar los encoders.
   - `REC`: pausa/reanuda el escaneo BLE. Detalles en `docs/CALIBRATION.md`.
5. Con el preset `P51`, el pie muestra `BPM` tras unos 5–6 s de señal PPG estable. Si hay
   BPM válido, MELODIC y GROOVE sincronizan su reloj (corcheas / semicorcheas) y muestran
   `BPM ... SYNC`; AMBIENT queda como pad liso con chorus lento. Para desactivar PPG/BPM y
   volver a `p21`, quitar `#define MUSE_PRESET_51` en `app.h` y recompilar.

## Limitaciones conocidas (v1.0)

- La calidad de Alpha depende del contacto de la vincha (sobre todo AF7/AF8); usar SETUP y `EDIT`.
- El BLINK es intencionalmente consciente/fuerte para no confundirse con EEG/EMG.
- PPG/BPM necesita preset `p51` en Muse 2; `p21` se obtiene quitando `MUSE_PRESET_51`.
- Sin Bluetooth audio, WiFi ni OTA: actualización por USB-MIDI con `tools/flash.py`.
- `repo`/`install` en `fm1.toml` son placeholders hasta publicar el repositorio de MuseFM.

## Cambios en `fm1-base`

- `bt/ble/ble_muse_gattc.c` (nuevo): cliente ATT/GATT de Muse 2 (servicio `0xFE8D`,
  características `273e0001/0003/0004/0005/0006/000a`, CCCD `0x0001`, comandos `h`, `pXX`, `s`),
  anillo de 64 notificaciones y contadores por canal.
- `bt/ble/ble_gattc.c`: incluye `ble_muse_gattc.c` cuando `BLE_MUSE_CLIENT` está definido
  (y deja los headers comunes fuera del `#ifdef`).
- `bt/ble/ble_scan.c`: el escáner acepta el servicio 16-bit `0xFE8D` y el nombre `Muse...`.
- `device/bt_own_central.c`: `plat_muse_pop` / `plat_muse_stats` para la app.
