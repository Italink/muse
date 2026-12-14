#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${1:-$REPO_ROOT/apps/muse-web/wasm}"
mkdir -p "$OUT_DIR"

em++ \
  "$REPO_ROOT/engine/muse/Analysis.cpp" \
  "$REPO_ROOT/engine/muse/private/RhythmTracker.cpp" \
  "$REPO_ROOT/engine/muse/private/ToneKernelWasmSimd.cpp" \
  "$REPO_ROOT/engine/muse/wasm/MuseWasmBridge.cpp" \
  -std=c++17 \
  -O3 \
  -flto \
  -msimd128 \
  -DSPECTRUM_BUILTIN_FFT \
  -DSPECTRUM_WASM_SIMD_BACKEND \
  -I"$REPO_ROOT/include" \
  -I"$REPO_ROOT/engine/muse" \
  -sMODULARIZE=1 \
  -sEXPORT_NAME=createMuseDspModule \
  -sENVIRONMENT=web,worker,node \
  -sALLOW_MEMORY_GROWTH=1 \
  -sINITIAL_MEMORY=16777216 \
  -sFILESYSTEM=0 \
  -sASSERTIONS=0 \
  -sNO_EXIT_RUNTIME=1 \
  "-sEXPORTED_FUNCTIONS=['_malloc','_free','_muse_wasm_create','_muse_wasm_destroy','_muse_wasm_reset','_muse_wasm_configure','_muse_wasm_push_interleaved','_muse_wasm_push_planar','_muse_wasm_band_count','_muse_wasm_bands_f32','_muse_wasm_beat_pulse','_muse_wasm_onset_pulse','_muse_wasm_rms_db','_muse_wasm_auto_gain_db','_muse_wasm_tempo_bpm','_muse_wasm_total_samples']" \
  "-sEXPORTED_RUNTIME_METHODS=['HEAPF32']" \
  -o "$OUT_DIR/muse-dsp.js"

ls -lh "$OUT_DIR"/muse-dsp.*
