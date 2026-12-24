# MuseFM — Motor Musical Generativo (Fase 3)

Código portable en `core/gen_engine/`, todo en punto fijo (sin `float` ni divisiones de
64 bits). Tests host:

```sh
core/gen_engine/tests/run.sh
```

## Módulos

- `scales.h/.c`: escalas y cuantizador.
  - Pentatónica menor (`PMIN`), Pentatónica mayor (`PMAJ`), Dórica (`DOR`), Lidia (`LYD`),
    Menor armónica (`HARM`), Mayor (`MAJ`).
  - `gen_scale_pitch()` acepta grados positivos o negativos (octavas automáticas);
    `gen_quantize()` busca la nota más cercana de la escala.
- `fm_voice.h/.c`: voz FM de 2 operadores.
  - Oscilador senoidal Q15 con 256 entradas + interpolación lineal; incrementos de fase por
    nota MIDI precalculados a 44.1 kHz (`gen_sine.h`).
  - Envolvente ADSR lineal en Q24, pan estéreo, índice de modulación `depth` (Q15 en ciclos;
    8192 = 0.25 ciclo ≈ 1.57 rad) y multiplicador del modulador 0..7.
  - `bend_q15` permite *pitch bend* fraccional sin multiplicaciones de 64 bits.
- `gen_engine.h/.c`: motor, modos, calibración y efectos.
  - 4 voces; delay estéreo con feedback (4096 muestras, 16 KB) y filtro de brillo de un polo.
  - `gen_engine_calib_start()` / `gen_engine_calib_tick()`: baseline de reposo de 6 s por
    banda EEG; `base[]` se usa para calcular activaciones Q12 (2048 = reposo).
  - `gen_engine_render()`: render por bloque de 256 frames, 24-bit estéreo, con MASTER.

## Modos

| Modo | Uso de controles |
| --- | --- |
| **AMBIENT** | 2 drones FM (root y grado 4) con ataque/release largos y un *chorus* estéreo muy lento (detune opuesto ±~5 cents a 0,07 Hz); Alpha+Theta modulan índice FM y Beta+Alpha el brillo; inclinación (`tilt_y`) abre filtro y delay/feedback; parpadeo dispara campanas de la escala; `shake` dispara una campana aguda. |
| **MELODIC** | Secuenciador de 8 pasos en la escala; **el BPM cardíaco bloquea el reloj con corcheas** (un paso = `330 750 / BPM` muestras; antes de la sincronía el tempo lo daba Beta/inclinación); Beta/Alpha siguen modulando registro y timbre; inclinación modula delay; parpadeo muta el patrón y añade una nota acentuada. Sin BPM válido vuelve al tempo por Beta/inclinación. |
| **GROOVE** | Ritmo de 16 pasos (semicorcheas) bloqueado al BPM cardíaco: kick en cada beat (voz 0), línea de bajo en corcheas con patrón de escala (voz 2), acordes en *stab* al inicio de cada compás (voces 3–5, progresión de 4 compases) y snare/accento FM por parpadeo o `shake` (voz 1). Alpha cambia el registro del bajo; inclinación abre filtro/delay. |

## Sincronía con frecuencia cardíaca

`gen_engine_set_heart_rate(e, bpm)` recibe el BPM del PPG (0 si aún no hay lock):

- **MELODIC:** el paso del secuenciador pasa a ser una **corchea** exacta del BPM
  (`beat_samples = 2 646 000 / bpm`, `step8 = beat / 2`), de modo que la música sigue
  directamente al corazón sin volverse demasiado rápida. La pantalla DSP muestra
  `BPM ... SYNC` cuando está enganchado.
- **AMBIENT:** no usa el pulso del BPM (se retiró para recuperar el carácter liso de las
  primeras versiones); los drones llevan un *chorus* estéreo lento.
- **GROOVE:** el beat/compás se calcula con el BPM cardíaco; sin señal usa un fallback de
  90 BPM. La pantalla DSP muestra `BPM ... SYNC` cuando está enganchado.

## Controles en el FM-1

- `ALGO` (encoder): cambia de modo (AMBIENT → MELODIC → GROOVE).
- `PRESET` (encoder): cambia de escala.
- `EDIT` (botón): reinicia la calibración de 6 s (también se inicia al conectar la Muse).
- `PLAY`: alterna LIVE ↔ DSP. La cabecera de la pantalla DSP muestra modo + escala.
- `REC`: pausa/reanuda el escaneo BLE.

## Mapeo de controles DSP → motor

La app envía las envolventes máximas por banda (`dsp_eeg_band_env_max`) a
`gen_engine_set_bands()`. El motor resta `base[]`, escala (×8, Gamma ×4) y suma 2048 para
obtener activaciones 0..4095 con suavizado por bloque. `tilt_x/y` se envían desde el
acelerómetro; `blink` y `shake` se notifican por evento. Todo el estado del motor vive en
`struct gen_engine` (≈22 KB de RAM incluyendo el delay).
