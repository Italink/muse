const factories = new Map();
export const variants = ['wasm-simd', 'wasm-scalar', 'javascript'];

export async function loadEngine(variant, rate, channels, bands = 64, binary) {
  if (!variants.includes(variant)) throw new Error('Unknown engine variant');
  if (!factories.has(variant)) factories.set(variant, import(`./assets/${variant}/spectrum-bench.mjs`));
  const { default: factory } = await factories.get(variant);
  const wasmBinary = variant === 'javascript' ? undefined : binary ??
    await (await fetch(new URL(`./assets/${variant}/spectrum-bench.wasm`, import.meta.url))).arrayBuffer();
  const module = await factory({ wasmBinary });
  const handle = module._bench_create(rate, channels, bands);
  if (!handle) throw new Error('Cannot create analyzer');
  const input = new Float32Array(module.HEAPF32.buffer, module._bench_input(handle), 256 * channels);
  const output = new Float64Array(module.HEAPF64.buffer, module._bench_output(handle), bands + 17);
  return {
    input, output,
    push(frames) { module._bench_push(handle, frames); },
    snapshot() { module._bench_snapshot(handle); return output; },
    destroy() { module._bench_destroy(handle); }
  };
}

export function summarize(timings) {
  const values = Array.from(timings).sort((a, b) => a - b);
  if (!values.length) throw new Error('No measurements');
  return { p50Ms: values[Math.floor(values.length * .5)], p95Ms: values[Math.floor(values.length * .95)],
    p99Ms: values[Math.floor(values.length * .99)], maxMs: values.at(-1) };
}

export async function offlineBenchmark({variant, pcm, rate, channels = 2, bands = 64, hop = 256, repeats = 5}) {
  const frames = pcm.length / channels;
  const runs = [];
  for (let trial = -1; trial < repeats; ++trial) {
    const engine = await loadEngine(variant, rate, channels, bands);
    const timings = new Float64Array(Math.ceil(frames / hop));
    const start = performance.now();
    for (let position = 0, block = 0; position < frames; position += hop, ++block) {
      const count = Math.min(hop, frames - position), tick = performance.now();
      engine.input.set(pcm.subarray(position * channels, (position + count) * channels));
      engine.push(count);
      timings[block] = performance.now() - tick;
    }
    const wallMs = performance.now() - start;
    engine.destroy();
    if (trial >= 0) runs.push({ wallMs, ...summarize(timings) });
  }
  const reference = await loadEngine(variant, rate, channels, bands), checkpoints = [];
  for (let position = 0, block = 0; position < frames; position += hop, ++block) {
    const count = Math.min(hop, frames - position);
    reference.input.set(pcm.subarray(position * channels, (position + count) * channels));
    reference.push(count);
    if (block % 97 === 0 || position + count === frames) checkpoints.push(Array.from(reference.snapshot()));
  }
  reference.destroy();
  return { variant, rate, channels, bands, hop, audioSeconds: frames / rate, runs, checkpoints };
}
