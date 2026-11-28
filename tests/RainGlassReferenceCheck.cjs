const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const root = path.resolve(__dirname, '..');
const candidate = path.resolve(process.env.RAIN_PACKAGE || path.join(root, 'wallpapers/rain-glass'));
const reference = path.join(root, 'wallpapers/spectrum-bars');
const defaults = folder => Object.fromEntries(JSON.parse(fs.readFileSync(path.join(folder, 'wallpaper.json'))).settings.map(item => [item.key, item.default]));
const expected = defaults(reference), actual = defaults(candidate);

function original(overrides = {}) {
  let clock = 0;
  let nextId = 0;
  const frames = new Map(), timers = new Map();
  const gradient = {addColorStop() {}};
  const context = new Proxy({createLinearGradient: () => gradient}, {
    get: (target, key) => key in target ? target[key] : () => {},
    set: (target, key, value) => {target[key] = value; return true;}
  });
  const canvas = {clientWidth: 1200, clientHeight: 675, width: 1200, height: 675, getContext: () => context};
  const overlay = {children: [], style: {}, getBoundingClientRect: () => ({width: 0, height: 0})};
  const sandbox = {
    window: {
      muse: {addEventListener() {}, postMessage() {}},
      museWallpaperDefaults: {...expected, ...overrides},
      museWallpaperSchema: JSON.parse(fs.readFileSync(path.join(reference, 'wallpaper.json'))).settings,
      museSceneStats: {spectrumFrames: 0, drawMs: 0, maxDrawMs: 0},
      museAmbient: {configure() {}}, addEventListener() {}, dispatchEvent() {}
    },
    document: {hidden: false, querySelector: key => key === '#spectrum' ? canvas : overlay,
      createElement: () => ({...canvas}), documentElement: {style: {setProperty() {}}}, body: {style: {}}},
    location: {search: ''}, URLSearchParams, performance: {now: () => clock},
    requestAnimationFrame: callback => {const id = ++nextId; frames.set(id, callback); return id;},
    setTimeout: (callback, delay) => {const id = ++nextId; timers.set(id, {callback, due: clock + delay}); return id;},
    ResizeObserver: class {observe() {}}, CustomEvent: class {}, innerWidth: 1200, innerHeight: 675
  };
  vm.createContext(sandbox);
  vm.runInContext(fs.readFileSync(path.join(reference, 'wallpaper.js'), 'utf8'), sandbox);
  vm.runInContext('previousFrame = 0; globalThis.testReference = {receiveAudio, render, heights: () => Array.from(heights)};', sandbox);
  return {
    receive(data, now) {clock = now * 1000; sandbox.testReference.receiveAudio(data);},
    step(now) {
      clock = now * 1000;
      for (const [id, timer] of [...timers]) if (timer.due <= clock) {timers.delete(id); timer.callback();}
      const pending = [...frames.values()]; frames.clear();
      for (const callback of pending) callback(clock);
      return sandbox.testReference.heights();
    }
  };
}

function current(overrides = {}) {
  const sandbox = {window: {}};
  vm.runInNewContext(fs.readFileSync(path.join(candidate, 'audio.js'), 'utf8'), sandbox);
  return new sandbox.RainGlassAudio({...actual, ...overrides});
}

const first = current(), firstRef = original();
const input = {streamId: 'first', bands: Array(256).fill(1)};
first.receive(input, 0); firstRef.receive(input, 0);
first.step(1 / 60, 1 / 60);
const firstExpected = firstRef.step(1 / 60);
console.log(JSON.stringify({candidate, defaults: {releaseMs: actual.releaseMs, referenceReleaseMs: expected.releaseMs},
  firstFrame: {reference: firstExpected[0], rainSpectrum: first.heights[0], rainDisplayed: first.lightHeights[0]}}, null, 2));
assert.equal(actual.releaseMs, expected.releaseMs, 'Default release must match the built-in reference, not the previous custom envelope');
assert.equal(actual.curtainCount, expected.barCount, 'Default visible strip count matches the reference');
assert.equal(first.heights.length, expected.barCount, 'Audio sampling uses the full reference resolution');
for (const key of ['gain', 'spectrumMirror', 'frameRate', 'analysisAdapt', 'analysisGainDb', 'analysisResponse', 'analysisPeakWidth', 'analysisContrast', 'analysisValleyFloor', 'analysisToneWeight']) {
  assert.equal(actual[key], expected[key], `Default response setting must match reference: ${key}`);
}
assert.equal(first.lightHeights[0], firstExpected[0], 'The rendered illumination must rise on the same first frame');

let checkedFrames = 0, checkedBands = 0, maxError = 0;
for (const mirror of [false, true]) for (const count of [16, 37, 141, 256]) for (const releaseMs of [0, 20, 220]) {
  const overrides = {spectrumMirror: mirror, releaseMs};
  const a = current({...overrides, curtainCount: count}), b = original(overrides);
  let now = 0;
  for (let frame = 0; frame < 180; frame++) {
    const dt = frame % 47 === 46 ? .25 : frame % 3 === 0 ? 1 / 30 : 1 / 60;
    now += dt;
    if (frame < 110 || frame >= 145) {
      const bands = frame % 11 === 0 ? [] : Array.from({length: frame % 7 === 0 ? 91 : 256}, (_, i) => {
        if (frame % 9 > 3) return 0;
        return (.04 + .88 * Math.pow(Math.max(0, Math.sin(i * .071 + frame * .67)), 6));
      });
      const data = {streamId: frame < 150 ? 'a' : 'b', bands, beatPulse: frame % 4 === 0 ? 1 : 0};
      a.receive(data, now); b.receive(data, now);
    }
    a.step(now, dt);
    const wanted = b.step(now);
    for (let i = 0; i < expected.barCount; i++) {
      const difference = Math.abs(a.lightHeights[i] - wanted[i]);
      maxError = Math.max(maxError, difference);
      assert(difference < 1e-10, `Rendered envelope differs from reference: mirror=${mirror} count=${count} releaseMs=${releaseMs} frame=${frame} band=${i}: ${a.lightHeights[i]} != ${wanted[i]}`);
      assert.equal(a.lightHeights[i], a.heights[i], 'There must be no secondary lighting envelope');
      checkedBands++;
    }
    checkedFrames++;
  }
}
const showroom = fs.readFileSync(path.join(candidate, 'showroom.js'), 'utf8');
const resumed = current(), resumedReference = original();
resumed.receive(input, 0); resumedReference.receive(input, 0);
resumed.step(1 / 60, 1 / 60); resumedReference.step(1 / 60);
resumed.step(.8, .8 - 1 / 60); resumedReference.step(.8);
assert.equal(resumed.lightHeights[0], 0);
resumed.receive(input, .9); resumedReference.receive(input, .9);
resumed.step(.9, .1);
assert.equal(resumed.lightHeights[0], resumedReference.step(.9)[0], 'Identical values after a stale stream must resume without a new source ID');
assert(!/pow\(max\(0\.0,amount\),\.72\)|Math\.pow\(value,\.72\)/.test(showroom), 'Remove the custom nonlinear height lift');
assert(!/mix\(texelFetch\(uBands/.test(showroom), 'Default columns must not interpolate neighbouring frequency bands');
console.log(JSON.stringify({checkedFrames, checkedBands, maxError}));
console.log('PASS built-in reference render replay, immediate attack, release, frequency grouping, mirroring, silence, stale stream and source reset');
