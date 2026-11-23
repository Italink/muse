import createSimd from '../assets/wasm-simd/spectrum-bench.mjs';
import createScalar from '../assets/wasm-scalar/spectrum-bench.mjs';

globalThis.performance ??= {now: () => Date.now()};

class VisualizerProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.settings = options.processorOptions;
    this.disposed = false;
    this.streamId = this.settings.streamId;
    this.pendingFrames = 0;
    this.port.onmessage = ({data}) => {
      if (data.type === 'dispose') this.dispose();
      if (data.type === 'reset' && !this.disposed) {
        this.streamId = data.streamId;
        this.pendingFrames = 0;
        if (this.handle) {
          this.module._bench_destroy(this.handle);
          this.handle = null;
          try {this.createAnalyzer();}
          catch (error) {this.port.postMessage({type: 'error', message: String(error)}); this.dispose();}
        }
      }
    };
    const factory = this.settings.variant === 'wasm-scalar' ? createScalar : createSimd;
    Promise.resolve(factory({wasmBinary: this.settings.binary, locateFile: () => 'preloaded.wasm'})).then(module => {
      if (this.disposed) return;
      this.module = module;
      this.createAnalyzer();
      this.port.postMessage({type: 'ready', sampleRate});
    }).catch(error => {this.port.postMessage({type: 'error', message: String(error)}); this.dispose();});
  }
  createAnalyzer() {
    const module = this.module;
    this.handle = module._bench_create(sampleRate, 2, 64);
    if (!this.handle) throw new Error('Cannot create analyzer');
    this.input = new Float32Array(module.HEAPF32.buffer, module._bench_input(this.handle), 512);
    this.output = new Float64Array(module.HEAPF64.buffer, module._bench_output(this.handle), 81);
  }
  dispose() {
    this.disposed = true;
    if (this.handle) this.module._bench_destroy(this.handle);
    this.handle = null;
  }
  process(inputs, outputs) {
    if (this.disposed) return false;
    if (!this.handle) return true;
    const input = inputs[0], output = outputs[0];
    const frames = output[0].length;
    try {
      for (let offset = 0; offset < frames; offset += 256) {
        const count = Math.min(256, frames - offset);
        for (let n = 0; n < count; ++n) for (let ch = 0; ch < 2; ++ch) {
          const value = input?.[ch]?.[offset + n] ?? input?.[0]?.[offset + n] ?? 0;
          this.input[n * 2 + ch] = value;
          output[ch][offset + n] = this.settings.silent ? 0 : value;
        }
        this.module._bench_push(this.handle, count);
      }
      this.pendingFrames += frames;
      if (this.pendingFrames >= sampleRate / 60) {
        this.pendingFrames %= sampleRate / 60;
        this.module._bench_snapshot(this.handle);
        const values = this.output.slice();
        this.port.postMessage({type: 'frame', values, streamId: this.streamId}, [values.buffer]);
      }
    } catch (error) {
      this.port.postMessage({type: 'error', message: String(error)});
      this.dispose();
    }
    return !this.disposed;
  }
}
registerProcessor('spectrum-visualizer', VisualizerProcessor);
