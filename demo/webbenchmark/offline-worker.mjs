import { offlineBenchmark, loadEngine } from './engine.mjs';
self.onmessage = async ({data}) => {
  try {
    if (data.kind === 'benchmark') self.postMessage({result: await offlineBenchmark(data)});
    else if (data.kind === 'analyze') {
      const {pcm, rate, channels, bands = 64} = data, engine = await loadEngine(data.variant, rate, channels, bands);
      const frames = [], started = performance.now();
      for (let position = 0; position < pcm.length / channels; position += 256) {
        const count = Math.min(256, pcm.length / channels - position);
        engine.input.set(pcm.subarray(position * channels, (position + count) * channels)); engine.push(count);
        if (position % 1024 === 0) frames.push(Array.from(engine.snapshot()));
      }
      self.postMessage({result: {rate, channels, bands, wallMs: performance.now() - started, frames,
        final: Array.from(engine.snapshot())}});
      engine.destroy();
    }
  } catch (error) { self.postMessage({error: error.stack || String(error)}); }
};
