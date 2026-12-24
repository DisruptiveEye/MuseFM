#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build and run MuseFM's portable generative engine tests (host).
set -eu
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
OUT="${TMPDIR:-/tmp}/musefm_gen_test"
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -I. -I../dsp -o "$OUT" tests/engine_test.c scales.c fm_voice.c gen_engine.c -lm
"$OUT"
