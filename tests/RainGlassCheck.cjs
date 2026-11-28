const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const root = path.resolve(__dirname, '../wallpapers/rain-glass');
const manifest = JSON.parse(fs.readFileSync(path.join(root, 'wallpaper.json')));
const sandbox = {window: {}};
vm.runInNewContext(fs.readFileSync(path.join(root, 'scene-settings.js'), 'utf8'), sandbox);
assert.equal(JSON.stringify(sandbox.window.museWallpaperSchema), JSON.stringify(manifest.settings));
const settings = {...sandbox.window.museWallpaperDefaults};
vm.runInNewContext(fs.readFileSync(path.join(root,'showroom.js'),'utf8'),sandbox);
vm.runInNewContext(fs.readFileSync(path.join(root,'lighting.js'),'utf8'),sandbox);
assert.equal(sandbox.window.rainSceneLighting.receiver.length,9);
assert(sandbox.window.rainSceneLighting.shader.includes('groundReceiver'));
for(const aspect of [16/9,900/1400,2560/1080]){
  const f=sandbox.window.rainShowroom.frame(aspect),b=sandbox.window.rainShowroom.bounds;
  assert(b[0]>=f[0] && b[0]+b[2]<=f[0]+f[2],'installation must remain inside the tested image crop');
  assert(b[1]>=f[1] && b[1]+b[3]<=f[1]+f[3]);
}
vm.runInNewContext(fs.readFileSync(path.join(root, 'light-patches.js'), 'utf8'), sandbox);
assert(sandbox.window.rainLightPatches.length>=6 && sandbox.window.rainLightPatches.length<=64);
for (const patch of sandbox.window.rainLightPatches) {
  assert.equal(patch.length, 12);
  assert(patch.every(Number.isFinite));
  assert(patch[4] >= 0 && patch[5] >= 0 && patch[6] > 0 && patch[7] > 0);
  assert(patch[4] + patch[6] <= 1.000001 && patch[5] + patch[7] <= 1.000001);
}
const keys = new Set(manifest.settings.map(item => item.key));
assert.equal(keys.size, manifest.settings.length);
for (const key of ['barCount','cityLightResponse','spectrumPlacement','spectrumDiffusion','plotX','plotWidth','plotHeight','baseline','surfaceLightStrength','accentColor']) {
  assert(!keys.has(key), 'retired setting: '+key);
}
assert.equal(settings.curtainCount,256);
assert.equal(settings.spectrumBrightness,.85);
assert.equal(settings.spectrumPosition,'front');
for (const item of manifest.settings) {
  if (item.type === 'number') assert(item.min <= item.default && item.default <= item.max && item.step > 0);
  if (item.type === 'select') assert(item.options.some(option => option.value === item.default));
  if (item.parent) assert(keys.has(item.parent));
  if (item.visibleWhen) for (const key of Object.keys(item.visibleWhen)) assert(keys.has(key));
  const seen = new Set([item.key]);
  let parent = item.parent;
  while (parent) {
    assert(!seen.has(parent), 'parameter hierarchy must be acyclic'); seen.add(parent);
    parent = manifest.settings.find(setting => setting.key === parent).parent;
  }
}
vm.runInNewContext(fs.readFileSync(path.join(root, 'audio.js'), 'utf8'), sandbox);
const Audio = sandbox.RainGlassAudio;
const audio = new Audio(settings);
const data = (bands, extra = {}) => ({streamId: 'a', bands, ...extra});
audio.receive(data(Array.from({length: 256}, (_, i) => i / 255), {beatPulse: 1}), 0);
for (let i = 1; i < 12; i++) audio.step(i / 60, 1 / 60);
assert(Math.max(...audio.heights) > .8);
assert.equal(audio.heights.length,256);
for (let i = 0; i < audio.heights.length; i++) assert.equal(audio.heights[i], audio.heights[audio.heights.length - 1 - i]);
assert(audio.heights[0] > audio.heights[audio.heights.length / 2], 'high bands at edges, low bands in center');
assert(audio.energy > 0 && audio.pulse > 0);
assert(Math.max(...audio.lightHeights)>0 && audio.lightPulse>0);
audio.receive(data([]), .2);
let previous = Math.max(...audio.heights);
for (let i = 13; i < 240; i++) {
  audio.step(i / 60, 1 / 60);
  const value = Math.max(...audio.heights);
  assert(value <= previous, 'silence release must not rebound'); previous = value;
}
assert.equal(previous, 0);
assert(audio.pulse < .001);
assert.equal(Math.max(...audio.lightHeights),0);
assert(audio.lightPulse<.001);
audio.receive(data(Array(256).fill(.8)), 5);
audio.step(5.02, .02);
assert(Math.max(...audio.heights) > .4);
audio.step(5.8, .1);
assert.equal(audio.active, false, 'stale stream must expire');
audio.receive(data(Array(256).fill(0), {streamId: 'b', beatPulse: 1}), 6);
assert.equal(Math.max(...audio.heights), 0, 'source change resets old spectrum');
assert.equal(Math.max(...audio.lightHeights),0,'source change resets old illumination');
assert.equal(audio.lightPulse,0);
audio.step(6.02, .02);
assert.equal(audio.pulse, 0, 'predicted beats cannot animate silence');
audio.receive(data([NaN, Infinity, -3, 4, 'bad']), 7);
audio.step(7.02, .02);
assert([...audio.heights].every(Number.isFinite));
assert(Math.max(...audio.heights) <= 1);
settings.showSpectrum = false;
for (let i = 0; i < 180; i++) {audio.receive(data([1]), 8 + i / 60); audio.step(8 + i / 60, 1 / 60);}
assert.equal(Math.max(...audio.heights), 0);
assert.equal(Math.max(...audio.lightHeights),0);
assert(audio.energy > .5, 'hiding spectrum must not disable rain audio');
settings.showSpectrum = true;
settings.spectrumMirror = false;
audio.receive(data(Array.from({length: 256}, (_, i) => i / 255), {streamId: 'c'}), 12);
audio.step(12.1, .1);
assert(audio.heights[audio.heights.length - 1] > audio.heights[0]);
const illumination=new Audio({...settings,curtainCount:96});
illumination.receive(data(Array(256).fill(1)),0);
illumination.step(1/60,1/60);
assert.equal(illumination.lightHeights[0],1,'illumination must use the reference immediate attack');
assert.equal(illumination.lightHeights[0],illumination.heights[0],'illumination must not apply a second envelope');
for(let i=2;i<=18;i++)illumination.step(i/60,1/60);
assert(illumination.lightHeights[0]>.95);
illumination.receive(data([]),.3);
let lastLight=illumination.lightHeights[0];
for(let i=19;i<240;i++){
  illumination.step(i/60,1/60);
  assert(illumination.lightHeights[0]<=lastLight,'illumination release must not rebound');
  lastLight=illumination.lightHeights[0];
}
assert.equal(lastLight,0);
console.log('PASS manifest/schema, parameter tree, mirrored frequency mapping, response, silence, stale audio, stream reset, invalid bands and independent rain energy');
