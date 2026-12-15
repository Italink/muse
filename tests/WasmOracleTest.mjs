import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';

const require = createRequire(import.meta.url);
const repoRoot = path.resolve(import.meta.dirname, '..');
const createMuseDspModule = require(path.join(repoRoot, 'apps/muse-web/wasm/muse-dsp.js'));

const PI = Math.PI;

function sparse(index, rate) {
  const t = index / rate;
  const a = t % 1.4;
  const note = [220, 261.6256, 329.6276, 293.6648][Math.floor(t / 1.4) % 4];
  const env = (1 - Math.exp(-a * 18)) * Math.exp(-a * 2.7);
  return Math.fround(
    env *
      (0.10 * Math.sin(2 * PI * note * t) +
        0.045 * Math.sin(2 * PI * note * 2 * t) +
        0.02 * Math.sin(2 * PI * note * 3 * t))
  );
}

function rock(index, rate) {
  const t = index / rate;
  const hash = (Math.imul(index, 747796405) + 2891336453) >>> 0;
  const noise = ((hash ^ (hash >>> 13)) & 65535) / 32768 - 1;
  const period = 0.43;
  const beat = t % period;
  const snare = (t + period) % (period * 2);
  const hat = t % (period / 2);
  const kick =
    0.48 * Math.exp(-beat * 25) * Math.sin(2 * PI * (48 * beat + 2.8 * (1 - Math.exp(-beat * 30))));
  const drum = 0.18 * Math.exp(-snare * 30) * noise + 0.045 * Math.exp(-hat * 100) * noise;
  const note = [110, 130.8128, 146.8324, 98][Math.floor(t / (period * 4)) % 4];
  const pluck = Math.exp(-beat * 5);
  const tone =
    Math.sin(2 * PI * note * t) +
    0.5 * Math.sin(2 * PI * note * 1.5 * t) +
    0.25 * Math.sin(2 * PI * note * 2 * t);
  const musical = 0.07 * Math.tanh(tone * 2.5) * pluck;
  const section = t > 8 && t < 12 ? 0.32 : 1.0;
  return Math.fround(Math.max(-1, Math.min(1, section * (kick + drum + musical))));
}

async function main() {
  const mod = await createMuseDspModule();
  const csvPath = path.join(repoRoot, 'tests/fixtures/confirmed-spectrum.csv');
  const rows = fs.readFileSync(csvPath, 'utf8').trim().split(/\r?\n/);

  const rate = 44100;
  const totalSamples = Number(rows[rows.length - 1].split(',')[0]) + 512;
  const chL = new Float32Array(totalSamples);
  const chR = new Float32Array(totalSamples);
  for (let i = 0; i < totalSamples; i++) {
    chL[i] = rock(i, rate);
    chR[i] = sparse(i, rate);
  }

  const h64 = mod._muse_wasm_create(rate, 2, 64);
  const ptrL = mod._malloc(256 * 4);
  const ptrR = mod._malloc(256 * 4);

  let rowIdx = 1;
  let matched = 0;
  let maxBandErr = 0;
  let maxRmsErr = 0;
  let maxGainErr = 0;

  for (let pos = 0; pos + 256 <= totalSamples && rowIdx < rows.length; pos += 256) {
    mod.HEAPF32.set(chL.subarray(pos, pos + 256), ptrL >> 2);
    mod.HEAPF32.set(chR.subarray(pos, pos + 256), ptrR >> 2);
    const produced = mod._muse_wasm_push_planar(h64, ptrL, ptrR, 256);
    if (!produced) continue;
    const cols = rows[rowIdx].split(',');
    if (mod._muse_wasm_total_samples(h64) === Number(cols[0])) {
      maxRmsErr = Math.max(maxRmsErr, Math.abs(mod._muse_wasm_rms_db(h64) - Number(cols[2])));
      maxGainErr = Math.max(maxGainErr, Math.abs(mod._muse_wasm_auto_gain_db(h64) - Number(cols[3])));
      const bandsPtr = mod._muse_wasm_bands_f32(h64) >> 2;
      for (let b = 0; b < 64; b++) {
        maxBandErr = Math.max(maxBandErr, Math.abs(mod.HEAPF32[bandsPtr + b] - Number(cols[4 + b])));
      }
      matched++;
      rowIdx++;
    }
  }
  mod._muse_wasm_destroy(h64);

  if (matched !== rows.length - 1) {
    throw new Error(`Expected ${rows.length - 1} matched oracle frames, got ${matched}`);
  }
  if (maxBandErr > 1e-6) {
    throw new Error(`WASM spectrum band error too large: ${maxBandErr}`);
  }
  if (maxRmsErr > 1e-11 || maxGainErr > 1e-11) {
    throw new Error(`WASM RMS/AutoGain error too large: rms=${maxRmsErr}, gain=${maxGainErr}`);
  }

  // Verify 256-band real-time tempo tracking on 6-second synthetic rock
  const h256 = mod._muse_wasm_create(48000, 2, 256);
  const n256 = 48000 * 6;
  const bL = new Float32Array(n256);
  const bR = new Float32Array(n256);
  for (let i = 0; i < n256; i++) {
    bL[i] = rock(i, 48000);
    bR[i] = sparse(i, 48000);
  }
  let beatPulses = 0;
  let onsetPulses = 0;
  for (let pos = 0; pos + 256 <= n256; pos += 256) {
    mod.HEAPF32.set(bL.subarray(pos, pos + 256), ptrL >> 2);
    mod.HEAPF32.set(bR.subarray(pos, pos + 256), ptrR >> 2);
    if (mod._muse_wasm_push_planar(h256, ptrL, ptrR, 256)) {
      if (mod._muse_wasm_beat_pulse(h256) > 0.1) beatPulses++;
      if (mod._muse_wasm_onset_pulse(h256) > 0.1) onsetPulses++;
    }
  }
  const bpm = mod._muse_wasm_tempo_bpm(h256);
  mod._muse_wasm_destroy(h256);
  mod._free(ptrL);
  mod._free(ptrR);

  if (Math.abs(bpm - 60 / 0.43) > 3.0 || beatPulses < 20 || onsetPulses < 50) {
    throw new Error(`WASM rhythm check failed: bpm=${bpm}, beats=${beatPulses}, onsets=${onsetPulses}`);
  }

  console.log(
    `PASS WASM oracle (${matched} frames, maxBandErr=${maxBandErr.toExponential(2)}, rmsErr=${maxRmsErr.toExponential(2)}, bpm=${bpm.toFixed(2)})`
  );
}

main().catch(err => {
  console.error(err);
  process.exit(1);
});
