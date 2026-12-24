# MuseFM

[![MuseFM home screen](docs/img/home.png)](docs/img/home.png)

MuseFM convierte el sintetizador **M-VAVE FM-1** en un instrumento musical autónomo controlado por una diadema **Muse 2** por Bluetooth LE. El FM-1 se conecta directamente a la Muse 2 (sin teléfono ni computadora), procesa EEG de 4 canales, parpadeos, acelerómetro y PPG, y genera música FM en tiempo real.

## Características (v1.0)

- **BLE central propio** en `fm1-base` (stack open-source, sin Bluetooth audio): detecta `0xFE8D` / `Muse-...`, se suscribe a EEG/ACC/PPG y envía `h`, `p51`, `s`, `d`.
- **DSP en punto fijo** (sin `float` ni divisiones de 64 bits):
  - 5 bandas EEG (Delta, Theta, Alpha, Beta, Gamma) con biquads Q14/Q15 y envolventes.
  - Detector de parpadeo consciente sobre AF7/AF8 (pasa-bajos, umbral adaptativo, coincidencia bilateral).
  - Inclinación, movimiento y sacudidas del acelerómetro.
  - Frecuencia cardíaca por PPG (autocorrelación, 45–180 BPM).
- **Motor FM generativo** en `core/gen_engine`:
  - **AMBIENT**: drones FM con chorus estéreo lento, campanas por parpadeo, inclinación para brillo/delay.
  - **MELODIC**: secuenciador en escala sincronizado al BPM cardíaco (corcheas).
  - **GROOVE**: kick, bajo, acordes y acento FM por latido/compás, sincronizado al corazón.
- **Interfaz TFT 240×240**: splash, HOME de 4 cuadrantes (ondas EEG, ACC, BLINK, corazón+BPM), DSP y SETUP con calidad de contacto y controles.
- **Controles físicos**: `ALGO` modo, `PRESET` escala, `SELECT` sensibilidad de parpadeo, `SEL` mute, `EDIT` calibración de 6 s, `SAVE` guardar, `PLAY` páginas, `REC` pausa/reanuda BLE.
- **Persistencia** en flash de modo, escala, root, umbral EOG y baseline de calibración.

## Hardware

- M-VAVE FM-1 (AC791N / pi32v2)
- Muse 2 (preset `p51` para EEG + ACC + PPG)
- Cable USB para flashear (el uso normal es autónomo)

## Compilar y flashear

Toolchain open pi32v2 en `firmware/fm1-base/.toolchain/open/...` (descargar con `tools/get_toolchain.sh` si no está):

```sh
cd firmware/fm1-base
FM1B_OPEN_TC="$PWD/.toolchain/open/pi32v2-llvm-23.1.7-3-macos-arm64/bin" \
  ../../.venv-build/bin/python tools/build.py ../../app --release 1.0
```

El paquete queda en `app/build/musefm-1.0.fwsc`. Para flashear por USB-MIDI (requiere `mido` y `python-rtmidi`, ver `app/tools/flash.py`):

```sh
../../.venv-arm64/bin/python ../../app/tools/flash.py \
  --package ../../app/build/musefm-1.0.fwsc --yes
```

Tests portables:

```sh
core/dsp/tests/run.sh
core/gen_engine/tests/run.sh
```

## Documentación

- [`docs/PLAN.md`](docs/PLAN.md) — plan y estado final de las fases.
- [`docs/ENGINE.md`](docs/ENGINE.md) — motor FM, modos y sincronía cardíaca.
- [`docs/DSP.md`](docs/DSP.md) — filtros, EOG, acelerómetro y PPG.
- [`docs/CALIBRATION.md`](docs/CALIBRATION.md) — calibración, persistencia y perfilado.
- [`docs/MUSE_GATT.md`](docs/MUSE_GATT.md) — protocolo BLE/GATT de Muse 2.
- [`app/README.md`](app/README.md) — compilación, pruebas host y controles.

## Limitaciones conocidas

- La calidad de Alpha depende del contacto de la vincha (sobre todo AF7/AF8); usar SETUP y `EDIT`.
- El BLINK es intencionalmente un parpadeo consciente/fuerte.
- PPG/BPM requiere preset `p51` en Muse 2.
- Sin Bluetooth audio, WiFi ni OTA; actualización por USB-MIDI.

## Licencia y créditos

- Licencia: **MPL-2.0** (ver `firmware/fm1-base/LICENSES` y cabeceras de archivo).
- Construido sobre [`fm1-base`](https://github.com/charlesvestal/fm1-base) (MPL-2.0) y el stack Bluetooth de Optimist.
