# MuseFM — Calibración y ajuste fino (Fase 5)

## Calibración de reposo (EEG)

- Se inicia automáticamente al conectar la Muse 2 (`READY`) y dura **6 s**; acumula las
  envolventes máximas de las 5 bandas y guarda su promedio en `base[5]`.
- El motor resta esa base y escala las activaciones Q12 (2048 = reposo).
- `EDIT` reinicia la calibración en cualquier momento (por ejemplo si el jugador se movió
  durante los primeros 6 s o cambió la posición de la vincha).
- La última calibración se persiste en `OBJ_SETTINGS` y se aplica al encender, hasta que la
  siguiente calibración la reemplace.

## Calidad de contacto

Página `SETUP` (`PLAY` hasta `SETUP CONTACT`): muestra `TP9/AF7/AF8/TP10` con una barra y un
valor aproximado en µV (suma de las 5 envolventes). Si un canal tiene un valor muy bajo
(p. ej. AF8 ≈ 1–2), revisar la colocación de la vincha en esa zona. El color pasa de ámbar a
cian cuando el valor supera 20.

## Sensibilidad de parpadeo

- El detector EOG usa `thr = 2 * ruido + floor`, con `floor` ajustable entre 400 y 6000 Q15
  (≈ 12–180 µV; por defecto 1400 ≈ 43 µV) mediante el encoder `SELECT`, en pasos de 200 Q15.
- En la página `DSP` se ve `EOG env/thr`; en `SETUP` se muestra `BLINK THR`.
- Además del umbral: pasa-bajos ~8 Hz, envolvente ataque-rápido/decaimiento-lento,
  4 muestras seguidas por encima del umbral, holdoff ~281 ms, debounce de 280 ms y
  coincidencia AF7/AF8 promedio. Se busca el **parpadeo consciente/fuerte**, no el normal.
- El valor de `floor` se persiste.

## Persistencia (`OBJ_SETTINGS`)

`settings_t` (magic `MSF1`) guarda: `mode`, `scale`, `root`, `blink_floor`, `base[5]`.

- Se carga en `app_init()` y se aplica al motor y al detector EOG.
- Cualquier cambio de `ALGO`, `PRESET` o `SELECT` marca los settings como sucios y se
  guarda automáticamente 1,5 s después (debounce de flash).
- `SAVE` fuerza el guardado inmediato (`SETTINGS SAVED` o `SAVE FAILED`).
- Al calibrar, la nueva `base[5]` se guarda igual que el resto.

## Perfilado (build actual)

- Imagen de app: **168 140 B** de un slot de 581 KB.
- RAM `.data+.bss`: **69 236 B / 98 304 B**; `.ram_text`: 3 928 B / 32 768 B;
  pool: 69 384 B / 344 064 B.
- El build verifica: sin multiplicaciones de 64 bits, sin soft-double, propio stack BLE,
  sin librerías JieLi y acceso a registros solo vía `felucca-bsp`.
- Host: el render del motor FM ocupa ~0,1 % del tiempo real de la Mac (incluye 6 voces,
  delay estéreo, filtro y log); el test host recorre 13,8 s simulados con 603 blits.
