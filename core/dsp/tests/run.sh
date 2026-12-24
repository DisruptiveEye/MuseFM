#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build and run MuseFM's portable DSP tests (host, no float in the DSP; the test generators use libm).
set -eu
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
OUT="${TMPDIR:-/tmp}/musefm_dsp_test"
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -I. -o "$OUT" tests/dsp_test.c eeg_bands.c eog_blink.c acc_tilt.c ppg_hr.c -lm
"$OUT"
