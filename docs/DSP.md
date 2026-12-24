# MuseFM — DSP en punto fijo (Fase 2)

Código portable en `core/dsp/`, sin `float` ni divisiones de 64 bits. Tests host en
`core/dsp/tests/`:

```sh
core/dsp/tests/run.sh
```

## Convenciones

- EEG: `uint16_t` 12-bit (0..4095) → Q15 centrado (`(raw - 2048) << 4`), `fs = 256 Hz`.
- Coeficientes biquad: Q14 (`int16_t`), estados y muestras Q15 (`int16_t`), Direct Form I.
- Envolventes: seguidor de valor absoluto a ~15 Hz (`alpha = 10090` en Q15).
- Acelerómetro: muestras crudas `int16_t` X/Y/Z, `fs = 52 Hz`.

## Bandas EEG (`eeg_bands.h/.c`)

Cinco biquads paso-banda RBJ por canal (TP9, AF7, AF8, TP10):

| Banda | f0 (Hz) | Q |
| --- | ---: | ---: |
| Delta | 2 | 0.71 |
| Theta | 6 | 1.20 |
| Alpha | 10 | 1.60 |
| Beta | 20 | 1.20 |
| Gamma | 38 | 2.00 |

`dsp_eeg_sample()` actualiza filtro y envolvente del canal; `dsp_eeg_band_env()` devuelve
el promedio Q15 de los 4 canales para una banda.

## Parpadeo EOG (`eog_blink.h/.c`)

Un detector por canal frontal (AF7 y AF8). Elimina deriva con un pasa-altos de ~0.5 Hz y
aplica un pasa-bajos de ~8 Hz (elimina EMG/ruido de alta frecuencia). La magnitud pasa por
una envolvente ataque-rápido/decaimiento-lento; el umbral es adaptativo
(`|eog| > 3 * ruido + 3000` en Q15, piso ≈ 91 µV) y debe superarse durante 4 muestras
seguidas (~16 ms). Holdoff de 72 muestras (~281 ms) y rearmado por histéresis. La app exige
coincidencia de ambos canales en ≤ 220 ms y aplica debounce de 280 ms, para rechazar
artefactos de un solo electrodo. En la página DSP, `EOG env/thr` muestra la envolvente frente
al umbral para calibrar.

## Frecuencia cardíaca PPG (`ppg_hr.h/.c`)

Entrada: una muestra cruda 24-bit a 64 Hz (canales infrared o red de Muse 2 con preset
`p51`). Cadena: eliminación de DC (`>>4`), AGC por desplazamiento, dos biquads pasa-altos
de 0.5 Hz + un pasa-bajos de 4 Hz (Q14), buffer circular de 4 s y autocorrelación sobre 3 s
para retardos 21..85 (45..180 BPM). Se acepta BPM tras tres estimaciones consistentes con
confianza ≥ 0.44 (Q10); se mantiene 3 s sin estimación válida. Se usa infrared como
primario y red como respaldo.

## Acelerómetro (`acc_tilt.h/.c`)

- Paso-bajo ~2.1 Hz (`ACC_LP_Q8 = 55`) para el vector de gravedad.
- Cosenos directores Q15 (`dx, dy, dz`) normalizados con `dsp_isqrt()`.
- `motion = env - base`: envolvente rápida (~0.25/muestra) menos base lenta (~0.016/muestra).
- Evento `shake` cuando `env > base + shake_level` (por defecto 1200 cuentas crudas,
  configurable con `dsp_acc_set_shake_level()`), holdoff de 9 muestras (~173 ms).

## Integración en la app

- La app alimenta la DSP en `muse_poll()` y pinta bandas (máximo entre los 4 canales, en
  µV aproximados y escala 8×), `BLINK`, `EOG env/thr`, `TILT`, `MOTION`, `SHAKE` y `BPM`.
  Para que la pantalla sea legible, las bandas, la inclinación y el movimiento se suavizan
  ~0.3–0.5 s solo para su visualización (la DSP conserva sus envolventes rápidas).
- Botón `PLAY`: alterna entre la pantalla BLE en vivo y la pantalla DSP.
- La pantalla BLE muestra `BPM` en el pie; `PRESET` es `P51` (PPG activo).
