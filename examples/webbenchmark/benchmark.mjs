import {variants} from './engine.mjs';

export function fixture(rate, seconds = 30, channels = 2, kind = 'music') {
  const pcm = new Float32Array(Math.round(rate * seconds) * channels);
  let random = 0x12345678;
  for (let n = 0; n < pcm.length / channels; ++n) {
    const t = n / rate, phase = t % .5;
    random ^= random << 13; random ^= random >>> 17; random ^= random << 5;
    const noise = ((random >>> 0) / 4294967296 - .5) * .008;
    const kick = phase < .09 ? .18 * Math.exp(-phase / .025) * Math.sin(2 * Math.PI * 85 * phase) : 0;
    const left = .09 * Math.sin(2 * Math.PI * 120 * t) * (.5 + .5 * Math.sin(2 * Math.PI * 2 * t)) + kick + noise;
    const right = .06 * Math.sin(2 * Math.PI * 1600 * t) + .035 * Math.sin(2 * Math.PI * (440 * t + 25 * t * t)) - kick;
    for (let ch = 0; ch < channels; ++ch) pcm[n * channels + ch] = kind === 'silence' ? 0 :
      kind === 'antiphase' ? (ch % 2 ? -left : left) : (ch % 2 ? right : left);
  }
  return pcm;
}

export function runWorker(settings) {
  return new Promise((resolve, reject) => {
    const worker = new Worker(new URL('./offline-worker.mjs', import.meta.url), {type: 'module'});
    worker.onerror = error => {worker.terminate(); reject(new Error(error.message));};
    worker.onmessage = ({data}) => {worker.terminate(); data.error ? reject(new Error(data.error)) : resolve(data.result);};
    worker.postMessage(settings);
  });
}

export async function runRealtime({variant = 'wasm-simd', pcm, rate = 48000, channels = 2, bands = 64,
  seconds = 8, warmup = 2, context, source, silent = true, onFrame} = {}) {
  const audio = context ?? new AudioContext({sampleRate: rate, latencyHint: 'interactive'});
  const binary = variant === 'javascript' ? undefined :
    await (await fetch(`./assets/${variant}/spectrum-bench.wasm`)).arrayBuffer();
  try {
    await audio.audioWorklet.addModule(new URL('./worklet.mjs', import.meta.url));
    const started = performance.now();
    const result = await new Promise((resolve, reject) => {
      const node = new AudioWorkletNode(audio, 'spectrum-processor', {numberOfInputs: 1, numberOfOutputs: 1,
        outputChannelCount: [channels], channelCount: channels, channelCountMode: 'explicit',
        processorOptions: {variant, pcm, binary, bands, channels, seconds, warmup, silent}});
      const timeout = setTimeout(() => {cleanup(); reject(new Error('AudioWorklet timed out'));}, (seconds + warmup + 15) * 1000);
      const onState = () => {if(audio.state === 'closed'){cleanup();reject(new DOMException('Audio stopped','AbortError'));}};
      const cleanup = () => {clearTimeout(timeout);audio.removeEventListener('statechange',onState);try{source?.disconnect(node);}catch{}node.disconnect();};
      audio.addEventListener('statechange',onState);
      node.onprocessorerror = () => {cleanup(); reject(new Error('AudioWorklet processor failed'));};
      node.port.onmessage = ({data}) => {
        if (data.ready && source instanceof AudioBufferSourceNode) source.start();
        if (data.frame) onFrame?.(data.frame);
        if (data.error) {cleanup(); reject(new Error(data.error));}
        if (data.result) {cleanup(); resolve(data.result);}
      };
      source?.connect(node); node.connect(audio.destination);
      audio.resume().catch(reject);
    });
    const measured = {variant, rate: audio.sampleRate, channels, bands, seconds, warmup,
      wallMs: performance.now() - started, baseLatencyMs: audio.baseLatency * 1000,
      outputLatencyMs: typeof audio.outputLatency === 'number' ? audio.outputLatency * 1000 : null,
      ...result, deadlineMs: result.quantum / audio.sampleRate * 1000,
      clock: 'Chromium trace required for callback timing'};
    return measured;
  } finally {
    if (!context) await audio.close();
  }
}

window.spectrumBenchmark = {variants, fixture, runWorker, runRealtime};
