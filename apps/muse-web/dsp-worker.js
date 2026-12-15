'use strict';

importScripts('./wasm/muse-dsp.js');

const HOP_SIZE = 256;
const BAND_COUNT = 256;

let wasmModule = null;
let wasmHandle = 0;
let ptrL = 0;
let ptrR = 0;
let audioPort = null;
let seq = 0;
let active = true;
let pendingInit = null;
let currentConfig = {
  adapt: true,
  gainDb: 0,
  bandwidthOffset: 1,
  peakWidth: 1.5,
  contrast: 1.2,
  valleyFloor: 0.02,
  toneWeight: 0.85
};

function applyWasmConfig() {
  if (!wasmModule || !wasmHandle) return;
  wasmModule._muse_wasm_configure(
    wasmHandle,
    currentConfig.adapt ? 1 : 0,
    currentConfig.gainDb,
    currentConfig.bandwidthOffset,
    currentConfig.peakWidth,
    currentConfig.contrast,
    currentConfig.valleyFloor,
    currentConfig.toneWeight
  );
}

function handlePcmPacket(packet) {
  if (!(packet instanceof Float32Array) || packet.length !== HOP_SIZE * 2) return;
  if (wasmModule && wasmHandle && active) {
    const left = packet.subarray(0, HOP_SIZE);
    const right = packet.subarray(HOP_SIZE, HOP_SIZE * 2);
    wasmModule.HEAPF32.set(left, ptrL >> 2);
    wasmModule.HEAPF32.set(right, ptrR >> 2);
    const produced = wasmModule._muse_wasm_push_planar(wasmHandle, ptrL, ptrR, HOP_SIZE);
    if (produced) {
      const count = wasmModule._muse_wasm_band_count(wasmHandle);
      const bandsPtr = wasmModule._muse_wasm_bands_f32(wasmHandle) >> 2;
      const bandsCopy = new Float32Array(count);
      bandsCopy.set(wasmModule.HEAPF32.subarray(bandsPtr, bandsPtr + count));
      self.postMessage(
        {
          type: 'frame',
          seq: ++seq,
          bands: bandsCopy,
          beatPulse: wasmModule._muse_wasm_beat_pulse(wasmHandle),
          onsetPulse: wasmModule._muse_wasm_onset_pulse(wasmHandle),
          rmsDb: wasmModule._muse_wasm_rms_db(wasmHandle),
          autoGainDb: wasmModule._muse_wasm_auto_gain_db(wasmHandle),
          tempoBpm: wasmModule._muse_wasm_tempo_bpm(wasmHandle),
          samples: wasmModule._muse_wasm_total_samples(wasmHandle)
        },
        [bandsCopy.buffer]
      );
    }
  }
  if (audioPort) {
    audioPort.postMessage(packet, [packet.buffer]);
  }
}

async function initWasm(sampleRate, config, port) {
  if (config && typeof config === 'object') {
    currentConfig = {...currentConfig, ...config};
  }
  if (audioPort) {
    audioPort.onmessage = null;
    try { audioPort.close(); } catch {}
  }
  audioPort = port || null;
  if (audioPort) {
    audioPort.onmessage = pEv => handlePcmPacket(pEv.data);
  }

  if (!wasmModule) {
    wasmModule = await createMuseDspModule({
      locateFile: path => `./wasm/${path}`
    });
    ptrL = wasmModule._malloc(HOP_SIZE * 4);
    ptrR = wasmModule._malloc(HOP_SIZE * 4);
  }
  if (wasmHandle) {
    wasmModule._muse_wasm_destroy(wasmHandle);
    wasmHandle = 0;
  }
  wasmHandle = wasmModule._muse_wasm_create(Math.round(sampleRate || 48000), 2, BAND_COUNT);
  applyWasmConfig();
  seq = 0;
  active = true;
  self.postMessage({type: 'ready', backend: 'cpp-wasm-simd128', sampleRate: Math.round(sampleRate || 48000)});
}

self.onmessage = ev => {
  const msg = ev.data;
  if (!msg || typeof msg !== 'object') return;
  if (msg.type === 'init') {
    pendingInit = initWasm(msg.sampleRate, msg.config, msg.audioPort).catch(err => {
      self.postMessage({type: 'error', message: String(err?.message || err)});
    });
  } else if (msg.type === 'configure') {
    if (msg.patch && typeof msg.patch === 'object') {
      currentConfig = {...currentConfig, ...msg.patch};
      applyWasmConfig();
    }
  } else if (msg.type === 'reset') {
    if (wasmModule && wasmHandle) {
      wasmModule._muse_wasm_reset(wasmHandle);
      seq = 0;
    }
  } else if (msg.type === 'active') {
    active = Boolean(msg.value);
  }
};
