# MuseFM — Plan del Proyecto

> **Estado v1.0:** Fases 0–5 completadas y validadas en hardware (Muse 2 + FM-1).
> Firmware stand-alone: BLE central propio, parser Muse 2, DSP en punto fijo, motor FM
> (AMBIENT / MELODIC / GROOVE) con sincronía cardíaca, home visual de 4 cuadrantes,
> calibración de reposo, persistencia de ajustes y empaquetado de release.

## Objetivo
Desarrollar un custom firmware **100% stand-alone** para el sintetizador **M-Vave FM-1** capaz de conectarse directamente por BLE a una diadema **Muse 2**, procesar en tiempo real la actividad cerebral (EEG), movimientos (acelerómetro) y parpadeos (EOG), y generar música evolutiva o melódica dentro del propio sintetizador.

---

## Arquitectura Confirmada

* **Plataforma base:** [`charlesvestal/fm1-base`](https://github.com/charlesvestal/fm1-base) (MPL-2.0) sobre `felucca-bsp`.
* **Stack BLE:** **`ble_stack = "own"`** (stack BLE open-source basado en *Optimist* en `bt/ble/`), sin enlazar librerías binarias ni tareas RTOS de JieLi.
* **Conexión directa Muse 2 ⇄ FM-1:** El FM-1 actúa como **BLE Central**, extiende el cliente ATT/GATT en `bt/ble/ble_gattc.c` y `bt/ble/ble_scan.c` para escanear la Muse 2, suscribirse a sus características EEG/Acelerómetro y enviar la secuencia de inicio GATT (`h\n`, preset, `s\n`).
* **Restricción del hardware (JieLi AC791N / `pi32v2`):** Sin FPU (`float`/`double` prohibidos) y sin divisiones de 64 bits. Todo el DSP y la síntesis se implementan en enteros / punto fijo (`Q15`/`Q12`).
* **Desacoplamiento preventivo:** La lógica de protocolo Muse 2, DSP y motor generativo vive en `core/` separada de la capa `fm1-base`, permitiendo probarla en `--host` en macOS y conservar la inversión si hiciera falta un plan B.

---

## Fases del Proyecto

### Fase 0 — Entorno, Toolchain y Base `fm1-base` en macOS
* **Estado:** Completada en v1.0.
* **Objetivo:** Tener la plantilla de `fm1-base` compilando tanto en modo `--host` (macOS nativo) como en `.fwsc` (contenedor `linux/amd64`).
* **Tareas:**
  1. Instalar `Pillow` en Python 3 y configurar un runtime de contenedores `linux/amd64` en macOS (Podman o Docker).
  2. Configurar la estructura del proyecto sobre `fm1-base` (`template/` como punto de partida de `app/`).
  3. Descargar el toolchain Linux `pi32v2` (`tools/get_toolchain.sh`) y el `fw-AC79_AIoT_SDK` (`uboot.boot`, `cfg_tool.bin`, `eq_cfg_hw.bin`).
  4. Compilar una prueba `--host` y un `.fwsc` sin cambios; verificar el modo rescate USB (`OCT-` al encender) y vuelta al firmware oficial.

### Fase 1 — Spike BLE GATT (Muse 2 ⇄ FM-1 directo)
* **Estado:** Completada en v1.0.
* **Objetivo:** Validar conexión BLE directa FM-1 → Muse 2 y recepción simultánea con audio estable.
* **Tareas:**
  1. Extender `bt/ble/ble_scan.c` / `ble_gattc.c` para detectar el servicio Muse 2 (`0xFE8D` / nombre `Muse-`), descubrir las características de Control (`273e0001-...`), EEG (`TP9`, `AF7`, `AF8`, `TP10`) y Acelerómetro (`273e000a-...`), activar CCCD (`0x0001`) y negociar MTU.
  2. Enviar secuencia de comandos (`h\n`, `p21`/`p51`, `s\n`) y comprobar recepción de paquetes en pantalla TFT mientras suena un tono de prueba FM.
* **Criterio de salida:** Stream estable de EEG + Acelerómetro sin *glitches* ni *underruns* de audio.

### Fase 2 — Decodificación y DSP en Punto Fijo (`pi32v2`)
* **Estado:** Completada en v1.0.
* **Objetivo:** Extraer señales musicales limpias en enteros (`Q15`/`Q12`) dentro del presupuesto de CPU del AC791N.
* **Tareas:**
  1. **Parser Muse 2:** decodificar muestras EEG de 12 bits a 256 Hz (`TP9`, `AF7`, `AF8`, `TP10`) y acelerómetro X/Y/Z (~50–52 Hz).
  2. **Bandas EEG (Delta, Theta, Alpha, Beta, Gamma):** filtros IIR pasa-banda (biquads en punto fijo) + envolvente suavizada (~15–20 Hz).
  3. **Detector de parpadeo (EOG):** detección de picos transientes en `AF7`/`AF8` con umbral adaptativo y *debounce* (~250–300 ms).
  4. **Movimiento / Inclinación:** cálculo suavizado de inclinación y detección de gestos/sacudidas en el acelerómetro.

### Fase 3 — Motor Musical Generativo Multimodo (FM-1)
* **Estado:** Completada en v1.0.
* **Objetivo:** Convertir la actividad cerebral, movimiento y parpadeos en música FM expresiva dentro del FM-1.
* **Módulos compartidos:**
  * Cuantizador de escalas (Pentatónica, Dórica, Lidia, Menor armónica, etc.) y *slew limiters* para modulación orgánica.
  * Calibración rápida (*baseline* de reposo de 5–10 s).
* **Modos:**
  1. **Ambient / Evolutivo (prioritario):** Drones y pads FM; Alpha/Theta modulan índice FM y brillo; parpadeo dispara campanas/notas en escala; inclinación abre filtro, delay/reverb y feedback.
  2. **Secuenciador / Melódico:** Arpegiador/secuenciador probabilístico; Beta/Alpha ajustan densidad y registro; inclinación varía octava/tempo; parpadeo muta el patrón o cambia la fundamental.
  3. **Gestual / Expresivo:** Control directo de timbre, *pitch bend*/vibrato con la cabeza y disparos por parpadeo.

### Fase 4 — Interfaz en pantalla TFT y controles físicos
* **Estado:** Completada en v1.0.
* **Objetivo:** Operación autónoma completa desde el panel del FM-1.
* **Tareas:**
  * Pantalla TFT 240×240 con estado BLE Muse 2, calidad de contacto, indicador de parpadeo, barras de bandas EEG/acelerómetro, modo activo y escala.
  * Controles físicos (encoders, botones y teclado capacitivo) para cambiar modo, escala, sensibilidad de parpadeo, *mute* y recalibración.

### Fase 5 — Calibración con hardware real y optimización
* **Estado:** Completada en v1.0.
* **Objetivo:** Estabilidad prolongada y ajuste musical fino con Muse 2 + FM-1 reales.
* **Tareas:**
  * Ajuste de umbrales con sesiones reales (diferenciar parpadeo voluntario de ruido muscular).
  * Perfilado de RAM, stack y tiempo de ISR de audio/radio.

---

## Estructura de Carpetas Sugerida

```text
MuseFM/
├── docs/                # Plan, mapa GATT de Muse 2, diseño DSP y mapeos musicales
├── core/                # Código C portable en punto fijo (independiente de la plataforma)
│   ├── muse_protocol/   # Parser EEG 12-bit y acelerómetro
│   ├── dsp/             # Biquads IIR punto fijo, detector EOG parpadeo, inclinación
│   └── gen_engine/      # Escalas, modos generativos y moduladores FM
├── app/                 # Aplicación MuseFM para fm1-base (UI TFT, panel, audio, BLE)
└── firmware/            # Base fm1-base (y referencias previas mientras se requieran)
```


---

## Estado final v1.0 (resumen)

* **BLE Muse 2:** central propio sobre `0xFE8D`, preset `p51` (EEG + ACC + PPG), reconexión y pausa con `REC`.
* **DSP:** 5 bandas EOG/EEG Q14/Q15, parpadeo consciente, inclinación/sacudida y BPM por autocorrelación PPG.
* **Motor:** AMBIENT (drones + chorus lento), MELODIC (secuenciador en corcheas), GROOVE (ritmo por latido y
  acordes); blink como evento expresivo y calibración de reposo de 6 s.
* **UI:** splash, HOME visual, DSP y SETUP; paleta blanca con `#0D1B3E`, `#00D2FF`, `#8A2BE2` y `#E024C2`.
* **Persistencia:** modo, escala, root, umbral EOG y baseline `base[5]` en `OBJ_SETTINGS`.

### Limitaciones conocidas

* La calidad de Alpha depende del contacto de la vincha (especialmente AF7/AF8); usar la página SETUP y `EDIT`.
* El BLINK está pensado como parpadeo voluntario/fuerte para evitar falsos positivos de EEG/EMG.
* PPG/BPM requiere preset `p51` (en Muse 2); para `p21` se desactiva con `MUSE_PRESET_51` en `app.h`.
* No incluye Bluetooth audio, WiFi ni OTA; la actualización es por USB-MIDI (`tools/flash.py`).
