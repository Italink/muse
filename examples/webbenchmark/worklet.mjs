import createSimd from './assets/wasm-simd/spectrum-bench.mjs';
import createScalar from './assets/wasm-scalar/spectrum-bench.mjs';
import createJs from './assets/javascript/spectrum-bench.mjs';

const factories = {'wasm-simd': createSimd, 'wasm-scalar': createScalar, javascript: createJs};
// This clock only feeds the engine's diagnostic field. Callback measurements
// come from Chromium tracing because AudioWorklet has no performance.now().
globalThis.performance ??= {now: () => Date.now()};

class SpectrumProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const settings = options.processorOptions;
    this.settings = settings;
    this.frames = 0; this.measured = 0; this.done = false;
    this.pcm = settings.pcm;
    this.lastFrame = currentFrame; this.frameGaps = 0;
    Promise.resolve(factories[settings.variant]({wasmBinary: settings.binary, locateFile: () => 'preloaded.wasm'})).then(module => {
      this.module = module;
      this.handle = module._bench_create(sampleRate, settings.channels, settings.bands);
      this.input = new Float32Array(module.HEAPF32.buffer, module._bench_input(this.handle), 256 * settings.channels);
      this.output = new Float64Array(module.HEAPF64.buffer, module._bench_output(this.handle), settings.bands + 17);
      this.port.postMessage({ready: true});
    }).catch(error => {this.done = true; this.port.postMessage({error: error.stack || String(error)});});
  }
  process(inputs, outputs) {
    if (this.done) return false;
    if (!this.module) return true;
    const count = outputs[0][0].length, channels = this.settings.channels;
    if (count > 256) { this.port.postMessage({error: 'Render quantum exceeds bridge capacity'}); return false; }
    if (this.frames && currentFrame !== this.lastFrame + this.quantum) ++this.frameGaps;
    this.lastFrame = currentFrame; this.quantum = count;
    for (let n = 0; n < count; ++n) for (let ch = 0; ch < channels; ++ch) {
      const value = this.pcm ? this.pcm[((this.frames + n) % (this.pcm.length / channels)) * channels + ch]
        : inputs[0]?.[ch]?.[n] ?? inputs[0]?.[0]?.[n] ?? 0;
      this.input[n * channels + ch] = value;
      if (!this.settings.silent) outputs[0][ch][n] = value;
    }
    this.module._bench_push(this.handle, count);
    if (this.frames >= sampleRate * this.settings.warmup) {
      this.measured += count;
    }
    this.frames += count;
    if (this.frames % (count * 12) === 0) {
      this.module._bench_snapshot(this.handle);
      this.port.postMessage({frame: Array.from(this.output)});
    }
    if (this.measured >= sampleRate * this.settings.seconds) {
      this.port.postMessage({result: {samples: this.measured, quantum: count, frameGaps: this.frameGaps}});
      this.module._bench_destroy(this.handle); this.done = true;
    }
    return !this.done;
  }
}
registerProcessor('spectrum-processor', SpectrumProcessor);
