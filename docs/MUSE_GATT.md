# Muse 2 — Especificación BLE GATT y Paquetes

## Servicio Primario
* **UUID 16-bit:** `0xFE8D` (`0000fe8d-0000-1000-8000-00805f9b34fb`)
* **Advertising:** anuncia el servicio `0xFE8D` (AD type `0x02`/`0x03`) y nombre local tipo `Muse-XXXX` (AD type `0x08`/`0x09`).

## Características GATT (`273eXXXX-4c4d-454d-96be-f03bac821358`)

| Canal | UUID | Dirección | Notas |
| --- | --- | --- | --- |
| Control | `273e0001-...` | Write / Notify | Comandos con prefijo de longitud + `\n` |
| EEG TP9 | `273e0003-...` | Notify | Temporal izquierdo, 256 Hz |
| EEG AF7 | `273e0004-...` | Notify | Frontal izquierdo, 256 Hz (parpadeo EOG) |
| EEG AF8 | `273e0005-...` | Notify | Frontal derecho, 256 Hz (parpadeo EOG) |
| EEG TP10 | `273e0006-...` | Notify | Temporal derecho, 256 Hz |
| Accelerometer | `273e000a-...` | Notify | 3 ejes X/Y/Z, ~52 Hz |
| PPG ambient | `273e000f-...` | Notify | PPG1, 64 Hz (Muse 2 / Muse S) |
| PPG infrared | `273e0010-...` | Notify | PPG2, 64 Hz (Muse 2 / Muse S) |
| PPG red | `273e0011-...` | Notify | PPG3, 64 Hz (Muse 2 / Muse S) |

## Presets (Muse 2)
* `p21`: 4 canales EEG + acelerómetro; sin PPG.
* `p51`: 4 canales EEG + acelerómetro + PPG (sin AUX). Es el preset que usa MuseFM para
  obtener frecuencia cardíaca. En Muse S el preset equivalente es `p61`.

## Secuencia de Inicio (Control `273e0001`)
1. Suscribir notificaciones (`CCCD = 0x0001`) en Control, TP9, AF7, AF8, TP10, Acelerómetro
   y PPG (ambient/infrared/red).
2. Enviar comandos (`ATT Write Request` si la característica soporta Write, o
   `ATT Write Command` si solo soporta Write Without Response; primer byte = longitud):
   * `h\n` → `{0x02, 'h', '\n'}` (halt)
   * `p51\n` → `{0x04, 'p', '5', '1', '\n'}` (preset 51: EEG + ACC + PPG)
   * `s\n` → `{0x02, 's', '\n'}` (start/save preset)
   * `d\n` → `{0x02, 'd', '\n'}` (resume stream)

## Formato de Paquetes (20 bytes)
* **EEG (TP9/AF7/AF8/TP10):**
  * Bytes `0..1`: contador de secuencia big-endian (16-bit).
  * Bytes `2..19`: 18 bytes = 12 muestras de 12 bits (`0..4095`), empaquetadas de 2 en 2 cada 3 bytes (`b0, b1, b2`):
    * `s0 = (b0 << 4) | (b1 >> 4)`
    * `s1 = ((b1 & 0x0F) << 8) | b2`
* **Acelerómetro:**
  * Bytes `0..1`: contador de secuencia big-endian (16-bit).
  * Bytes `2..19`: 3 muestras consecutivas de `(X, Y, Z)` en enteros con signo 16-bit big-endian.
* **PPG (ambient/infrared/red):**
  * Bytes `0..1`: contador de secuencia big-endian (16-bit).
  * Bytes `2..19`: 6 muestras consecutivas de 24-bit sin signo big-endian (`(b0<<16)|(b1<<8)|b2`),
    64 Hz por canal. Para frecuencia cardíaca se usan infrared y red; ambient es referencia.
