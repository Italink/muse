import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import crypto from 'node:crypto';
import {spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import {createServer, repoRoot, buildRoot} from './server.mjs';

const require = createRequire(import.meta.url);
let chromium;
try { ({chromium} = require(path.join(repoRoot, 'build/web-tools/node_modules/playwright'))); }
catch { throw new Error('Run: npm install --prefix build/web-tools playwright'); }
const browserPath = process.env.SPECTRUM_BROWSER ?? 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
const quick = process.argv.includes('--quick');
const skipRealtime = process.argv.includes('--offline-only');
const outputFlag = process.argv.indexOf('--output');
if (outputFlag >= 0 && (!process.argv[outputFlag + 1] || process.argv[outputFlag + 1].startsWith('--')))
  throw new Error('Pass a file path after --output');
const outputPath = outputFlag < 0 ? path.join(repoRoot, 'docs/research/experiments/web-audio-benchmark-results.json') :
  path.resolve(process.argv[outputFlag + 1]);
fs.mkdirSync(path.dirname(outputPath), {recursive: true});
const realtimeOnly = process.argv.includes('--realtime-only');
const previous = realtimeOnly ? JSON.parse(fs.readFileSync(outputPath,'utf8')) : undefined;
fs.mkdirSync(path.join(buildRoot, 'fixtures'), {recursive: true});
const server = await createServer(0);
const browser = await chromium.launch({executablePath: browserPath, headless: !process.argv.includes('--headed'),
  args: ['--autoplay-policy=no-user-gesture-required', '--disable-background-timer-throttling', '--disable-renderer-backgrounding']});
const context = await browser.newContext({viewport: {width: 1280, height: 1000}});
const page = await context.newPage();
const errors = [];
page.on('pageerror', error => errors.push(error.message));
const results = {date: new Intl.DateTimeFormat('sv-SE',{timeZone:'Asia/Shanghai'}).format(new Date()),
  recordedAtUtc: new Date().toISOString(), environment: {platform: os.platform(), release: os.release(),
  cpu: os.cpus()[0].model, logicalProcessors: os.cpus().length, node: process.version,
  browser: await browser.version(), headless: !process.argv.includes('--headed')},
  offline: previous?.offline ?? [], realtime: [], correctness: previous?.correctness ?? []};
if (previous) results.offlineEnvironment = previous.offlineEnvironment ?? previous.environment;
const save = () => fs.writeFileSync(outputPath, JSON.stringify(results, null, 2) + '\n');
const median = values => [...values].sort((a,b) => a-b)[Math.floor(values.length / 2)];
const quantiles = values => {const x = values.sort((a,b)=>a-b);return {callbacks:x.length,
  p50Ms:x[Math.floor(x.length*.5)],p95Ms:x[Math.floor(x.length*.95)],p99Ms:x[Math.floor(x.length*.99)],maxMs:x.at(-1),
  callbackTotalMs:x.reduce((a,b)=>a+b,0)};};
const compare = (label, actual, expected) => {
  if (actual.length !== expected.length) throw new Error(`${label}: checkpoint count differs`);
  let maximum = 0;
  actual.forEach((row,index) => {
    if (row.length !== expected[index].length) throw new Error(`${label}: frame size differs`);
    row.forEach((value, column) => {
      if (!Number.isFinite(value)) throw new Error(`${label}: non-finite output`);
      maximum = Math.max(maximum, Math.abs(value-expected[index][column]));
    });
  });
  results.correctness.push({label,checkpoints:actual.length,maxAbsoluteError:maximum,tolerance:1e-6,passed:maximum <= 1e-6});
  if (maximum > 1e-6) throw new Error(`${label}: error ${maximum}`);
};
const nativeRun = (variant, file, rate, channels, bands, hop, repeats, paced = false) => {
  const exe = path.join(buildRoot, 'obj', variant, 'spectrum-bench.exe');
  const run = spawnSync(exe, [file,String(rate),String(channels),String(bands),String(hop),String(repeats),...(paced?['realtime']:[])],
    {encoding:'utf8',maxBuffer:64*1024*1024});
  if (run.status !== 0) throw new Error(`${variant}: ${run.stderr || run.error || run.stdout}`);
  return JSON.parse(run.stdout);
};

try {
  await page.goto(`http://127.0.0.1:${server.address().port}`);
  await page.waitForFunction(() => window.spectrumBenchmark);
  Object.assign(results.environment, await page.evaluate(() => ({userAgent:navigator.userAgent,
    crossOriginIsolated, hardwareConcurrency:navigator.hardwareConcurrency, timerResolutionProbeMs:(()=>{let a=performance.now(),b=a;while(b===a)b=performance.now();return b-a;})()})));
  const snapshotRoot = path.join(buildRoot, 'muse-source');
  const sourceLocation = file => path.join(file.startsWith('examples/') ? repoRoot : snapshotRoot, file);
  const sources = ['src/muse/Analysis.cpp','src/muse/private/RhythmTracker.cpp','src/muse/private/RhythmTrackerPrivate.h',
    'include/spectrum/Analysis.h','examples/webbenchmark/Bridge.cpp','examples/webbenchmark/ToneKernelWasm.cpp'];
  results.environment.sourceSha256 = Object.fromEntries(sources.map(file => [file,crypto.createHash('sha256').update(
    fs.readFileSync(sourceLocation(file))).digest('hex')]));
  results.environment.sourceSnapshot = JSON.parse(fs.readFileSync(path.join(snapshotRoot,'manifest.json'),'utf8').replace(/^\uFEFF/,''));
  results.environment.gitHead = spawnSync('git',['rev-parse','HEAD'],{cwd:repoRoot,encoding:'utf8'}).stdout.trim();
  results.environment.gitStatus = spawnSync('git',['status','--short'],{cwd:repoRoot,encoding:'utf8'}).stdout.trim();
  results.environment.toolchain = {native: 'MSVC 19.44 x64, /O2 /fp:precise, IPO; AVX2 in separate object',
    web: 'Emscripten 4.0.23 / LLVM, -O3 -ffp-contract=off; SIMD -msimd128; JavaScript -sWASM=0'};
  results.environment.assets = Object.fromEntries(['wasm-simd','wasm-scalar','javascript'].map(variant => {
    const directory=path.join(buildRoot,'assets',variant);
    return [variant,Object.fromEntries(fs.readdirSync(directory).filter(file=>/\.(mjs|wasm)$/.test(file)).map(file=>{
      const bytes=fs.readFileSync(path.join(directory,file));return [file,{bytes:bytes.length,sha256:crypto.createHash('sha256').update(bytes).digest('hex')}];
    }))];
  }));
  const variants = ['native-avx2','native-scalar','wasm-simd','wasm-scalar','javascript'];
  const cases = realtimeOnly ? [] : quick ? [{name:'quick',rate:48000,channels:2,bands:64,seconds:2,kind:'music'}] : [
    {name:'music-44100',rate:44100,channels:2,bands:64,seconds:30,kind:'music'},
    {name:'music-48000',rate:48000,channels:2,bands:64,seconds:30,kind:'music'},
    {name:'dense-160',rate:48000,channels:2,bands:160,seconds:30,kind:'music'},
    {name:'silence',rate:48000,channels:2,bands:64,seconds:3,kind:'silence',checkOnly:true},
    {name:'antiphase',rate:48000,channels:2,bands:64,seconds:3,kind:'antiphase',checkOnly:true},
    {name:'mono-tail',rate:44100,channels:1,bands:17,seconds:3,kind:'music',checkOnly:true},
    {name:'eight-channel',rate:48000,channels:8,bands:64,seconds:2,kind:'music',checkOnly:true}
  ];
  for (const test of cases) {
    const hop = 256, repeats = test.checkOnly || quick ? 1 : 5;
    const pcm = await page.evaluate(test => Array.from(window.spectrumBenchmark.fixture(test.rate,test.seconds,test.channels,test.kind)),test);
    const file = path.join(buildRoot, 'fixtures', `${test.name}.f32`);
    fs.writeFileSync(file, Buffer.from(new Float32Array(pcm).buffer));
    const inputSha256 = crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
    let reference;
    for (const variant of variants) {
      console.log(`offline ${test.name} ${variant}`);
      const result = variant.startsWith('native') ? nativeRun(variant,file,test.rate,test.channels,test.bands,hop,repeats) :
        await page.evaluate(async ({test,variant,hop,repeats}) => {
          const bytes = await (await fetch(`/fixtures/${test.name}.f32`)).arrayBuffer();
          return window.spectrumBenchmark.runWorker({kind:'benchmark',variant,pcm:new Float32Array(bytes),
            rate:test.rate,channels:test.channels,bands:test.bands,hop,repeats});
        },{test,variant,hop,repeats});
      if (!reference) reference = result.checkpoints;
      compare(`${test.name}/${variant}`,result.checkpoints,reference);
      const wallMs = median(result.runs.map(run => run.wallMs));
      results.offline.push({...test,variant,hop,inputSha256,frames:pcm.length/test.channels,runs:result.runs,
        wallMs,realTimeFactor:wallMs/(test.seconds*1000),speedup:test.seconds*1000/wallMs});
      save();
    }
    if (test.name === 'music-48000' || quick) {
      for (const variant of ['native-avx2','wasm-simd','javascript']) {
        const alternate = variant.startsWith('native') ? nativeRun(variant,file,test.rate,test.channels,test.bands,127,1) :
          await page.evaluate(async ({test,variant}) => window.spectrumBenchmark.runWorker({kind:'benchmark',variant,
            pcm:new Float32Array(await (await fetch(`/fixtures/${test.name}.f32`)).arrayBuffer()),rate:test.rate,
            channels:test.channels,bands:test.bands,hop:127,repeats:1}),{test,variant});
        compare(`${test.name}/${variant}/irregular-127-final`,[alternate.checkpoints.at(-1)],[reference.at(-1)]);
      }
    }
  }
  if (!skipRealtime) {
    const cdp = await context.newCDPSession(page);
    for (const bands of quick ? [64] : [64,160]) {
      const seconds = quick ? 2 : 8, rate = 48000, channels = 2;
      const file = path.join(buildRoot,'fixtures',`realtime-${bands}.f32`);
      const period = new Float32Array(await page.evaluate(rate=>Array.from(window.spectrumBenchmark.fixture(rate,2)),rate));
      const pcm = new Float32Array(rate*seconds*channels);
      for(let offset=0;offset<pcm.length;offset+=period.length) pcm.set(period.subarray(0,Math.min(period.length,pcm.length-offset)),offset);
      fs.writeFileSync(file,Buffer.from(pcm.buffer));
      const inputPeriodSha256 = crypto.createHash('sha256').update(Buffer.from(period.buffer)).digest('hex');
      for (const variant of variants) {
        console.log(`realtime bands=${bands} ${variant}`);
        if (variant.startsWith('native')) {
          const result = nativeRun(variant,file,rate,channels,bands,128,1,true);
          results.realtime.push({variant,rate,channels,bands,seconds,warmup:2,inputPeriodSeconds:2,inputPeriodSha256,mode:'paced PCM replay, no audio device',
            quantum:128,deadlineMs:128/rate*1000,...result.runs[0]});
        } else {
          const events = [];
          const onData = event => events.push(...event.value);
          cdp.on('Tracing.dataCollected', onData);
          await cdp.send('Tracing.start',{transferMode:'ReportEvents',traceConfig:{recordMode:'recordContinuously',
            includedCategories:['disabled-by-default-audio-worklet','disabled-by-default-webaudio.audionode'],excludedCategories:['*']}});
          const result = await page.evaluate(async ({variant,rate,channels,bands,seconds}) =>
            window.spectrumBenchmark.runRealtime({variant,pcm:window.spectrumBenchmark.fixture(rate,2),rate,channels,bands,seconds,warmup:2}),
            {variant,rate,channels,bands,seconds});
          const complete = new Promise(resolve => cdp.once('Tracing.tracingComplete',resolve));
          await cdp.send('Tracing.end'); const traceStatus = await complete;
          cdp.off('Tracing.dataCollected', onData);
          if (traceStatus.dataLossOccurred) throw new Error('Trace data lost');
          const name = 'AudioWorkletProcessor::Process (author script execution)';
          let author = events.filter(event => event.name === name && event.ph === 'X');
          if (!author.length) {
            const stack = new Map();
            for (const event of events) {
              if (event.name !== name) continue;
              const key = `${event.pid}:${event.tid}`;
              if (event.ph === 'B') stack.set(key,event);
              if (event.ph === 'E' && stack.has(key)) {const start=stack.get(key);author.push({...start,dur:event.ts-start.ts});stack.delete(key);}
            }
          }
          author.sort((a,b)=>a.ts-b.ts);
          if (author.length < result.samples/result.quantum) throw new Error(`Missing callback spans: ${author.length}`);
          author = author.slice(-Math.round(result.samples/result.quantum));
          const times = author.map(event=>event.dur/1000), stats = quantiles(times);
          results.realtime.push({...result,mode:'AudioWorklet, synthetic PCM, silent output, Chromium author callback trace',
            inputPeriodSeconds:2,inputPeriodSha256,
            ...stats,threadCpu:author.every(event=>typeof event.tdur==='number')?quantiles(author.map(event=>event.tdur/1000)):null,
            overBudget:times.filter(value=>value>result.deadlineMs).length,traceDataLoss:false});
          fs.writeFileSync(path.join(buildRoot,`trace-${variant}-${bands}.json`),JSON.stringify({traceEvents:events}));
        }
        save();
      }
    }
  }
  if (errors.length) throw new Error(errors.join('\n'));
  for (const [file, hash] of Object.entries(results.environment.sourceSha256)) {
    if (crypto.createHash('sha256').update(fs.readFileSync(sourceLocation(file))).digest('hex') !== hash)
      throw new Error(`Source changed during benchmark: ${file}`);
  }
  results.passed = true;
  save();
  await page.reload();
  await page.waitForFunction(()=>document.getElementById('machine').textContent.length>0);
  await page.screenshot({path:path.join(buildRoot,'web-demo.png'),fullPage:true});
  console.log(`Saved ${outputPath}`);
} catch (error) {
  results.passed = false; results.error = error.stack; save(); throw error;
} finally { await browser.close(); await new Promise(resolve=>server.close(resolve)); }
