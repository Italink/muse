import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';
import {createServer, repoRoot} from '../webbenchmark/server.mjs';
import {NativeBridge} from './native-server.mjs';
const require = createRequire(import.meta.url), {chromium} = require(path.join(repoRoot, 'build/web-tools/node_modules/playwright'));
const backend = new NativeBridge({nativeAutoStart: true}), server = await createServer(0, {nativeBridge: backend});
const base = `http://127.0.0.1:${server.address().port}`, directory = path.join(repoRoot, 'build/web-visualizer-check');
fs.mkdirSync(directory, {recursive: true});
const browser = await chromium.launch({headless: true, ignoreDefaultArgs: ['--mute-audio'], args: ['--autoplay-policy=no-user-gesture-required'],
  executablePath: process.env.SPECTRUM_BROWSER ?? 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'});
const errors = [], requests = [];
try {
  assert.equal((await (await fetch(base + '/native/status')).json()).available, true);
  const {devices} = await (await fetch(base + '/native/devices')).json(); assert.ok(devices.length > 0);
  assert.equal((await fetch(base + '/native/status', {headers: {Origin: 'https://example.com'}})).status, 403);
  const page = await browser.newPage({viewport: {width: 1440, height: 1000}});
  page.on('pageerror', error => errors.push(error.message)); page.on('request', request => requests.push(request.url()));
  await page.goto(base + '/visualizer/');
  await page.evaluate(async () => {const context = new AudioContext(), osc = context.createOscillator(), gain = context.createGain(); gain.gain.value = 0; osc.connect(gain).connect(context.destination); osc.start(); await context.resume(); window.nativeTestAudio = context;});
  await page.waitForFunction(() => window.spectrumVisualizer?.state === 'playing' && window.spectrumVisualizer.frame.ready, {}, {timeout: 45000});
  const initial = await page.evaluate(() => window.spectrumVisualizer.frame);
  assert.equal(initial.heights.length, 256); assert.equal(initial.stems.vocals.frequenciesHz.length, 256);
  assert.equal(initial.backend, 'native-stems'); assert.equal(initial.separation.model, 'SCNet');
  assert.match(initial.separation.provider, /DirectML/);
  assert.deepEqual(Object.keys(initial.stems).sort(), ['bass', 'drums', 'other', 'vocals']);
  assert.deepEqual(Array.from(initial.heights), Array.from(initial.stems.vocals.heights));
  assert.equal(requests.some(url => url.includes('spectrum-bench.wasm')), false);
  assert.equal(await page.locator('.audio-dock, .brand, footer, #system-output, #play-pause, #seek, #output-device').count(), 0);
  assert.equal(await page.getByRole('button').count(), 1);
  const layout = await page.evaluate(() => {
    const cover = document.querySelector('.media-art').getBoundingClientRect(), lyrics = document.querySelector('#lyric-lines').getBoundingClientRect();
    const spectrum = document.querySelector('#spectrum').getBoundingClientRect();
    return {coverCenter: cover.x + cover.width / 2, viewportCenter: innerWidth / 2, coverBottom: cover.bottom,
      lyricsTop: lyrics.top, spectrumTop: spectrum.top, viewportHeight: innerHeight};
  });
  assert.ok(Math.abs(layout.coverCenter - layout.viewportCenter) < 1);
  assert.ok(Math.abs(layout.spectrumTop - (layout.viewportHeight - 224)) < 1);
  await page.waitForFunction(() => document.querySelector('#now-playing').dataset.lyricsStatus && document.querySelector('#now-playing').dataset.lyricsStatus !== 'loading', {}, {timeout: 45000});
  const realMedia = {title: await page.locator('#media-title').textContent(), hasCover: await page.locator('#media-cover').isVisible(),
    lyricsStatus: await page.locator('#now-playing').getAttribute('data-lyrics-status')};
  await page.screenshot({path: path.join(directory, 'native-desktop.png')});
  await page.getByRole('button', {name: '隐藏效果设置'}).click();
  assert.equal(await page.locator('#effects-panel').isVisible(), false);
  await page.screenshot({path: path.join(directory, 'minimal-hidden.png')});
  await page.reload();
  await page.waitForFunction(() => window.spectrumVisualizer?.state === 'playing');
  assert.equal(await page.locator('#effects-panel').isVisible(), false);
  await page.getByRole('button', {name: '显示效果设置'}).click();
  assert.equal(await page.locator('#effects-panel').isVisible(), true);
  await page.keyboard.press('Escape'); assert.equal(await page.locator('#effects-panel').isVisible(), false);
  const client = [...backend.sessions.keys()][0]; backend.sessions.get(client).kill();
  await page.waitForFunction(() => window.spectrumVisualizer.state === 'error');
  await page.waitForFunction(() => window.spectrumVisualizer.state === 'playing', {}, {timeout: 20000});
  assert.equal(await page.locator('#notice').isVisible(), false, 'Realtime mode must reconnect without playback buttons');
  await page.evaluate(async () => {
    const {NowPlayingView} = await import('./now-playing.mjs'), view = new NowPlayingView(); view.setActive(true);
    view.receive({trackKey: 'fixture', available: true, title: '<script>fixture</script>', artist: 'Fixture artist', cover: '', position: 1.25,
      timelineValid: true, playing: false, lyrics: {status: 'timed', lines: [{seconds: 0, text: 'First'}, {seconds: 1, text: 'Current'}, {seconds: 2, text: 'Next'}]}});
    view.draw(performance.now() / 1000);
  });
  assert.equal(await page.locator('#lyric-current').textContent(), 'Current');
  assert.equal(await page.locator('#media-title script').count(), 0);
  const mediaFallback = await page.evaluate(async () => {
    const {NowPlayingView} = await import('./now-playing.mjs'), view = new NowPlayingView(); view.setActive(true);
    view.receive({trackKey: 'plain', available: true, title: 'Another', cover: '', lyrics: {status: 'plain', plain: 'Plain lyrics'}}); view.draw(performance.now() / 1000);
    const plain = document.querySelector('#lyric-plain').textContent;
    view.receive({trackKey: 'empty', available: false, lyrics: {status: 'missing'}}); view.draw(performance.now() / 1000);
    return {plain, title: document.querySelector('#media-title').textContent, hidden: document.querySelector('#lyric-plain').hidden, coverHidden: document.querySelector('#media-cover').hidden};
  });
  assert.deepEqual(mediaFallback, {plain: 'Plain lyrics', title: '', hidden: true, coverHidden: true});
  const mobile = await browser.newPage({viewport: {width: 390, height: 844}}); await mobile.goto(base + '/visualizer/');
  await mobile.waitForFunction(() => window.spectrumVisualizer?.state === 'playing');
  assert.equal(await mobile.locator('#effects-panel').isVisible(), false);
  assert.equal(await mobile.evaluate(() => document.documentElement.scrollWidth <= innerWidth), true);
  await mobile.screenshot({path: path.join(directory, 'native-mobile.png')});
  await mobile.close(); await page.close();
  const shutdownDeadline = Date.now() + 8000;
  while (backend.processes.size && Date.now() < shutdownDeadline) await new Promise(resolve => setTimeout(resolve, 100));
  assert.equal(backend.processes.size, 0, 'Closing the page must release its capture processes');
  assert.deepEqual(errors, []);
  const result = {passed: true, devices: devices.length, sampleRate: initial.sampleRate, nativeAnalysis: true, wasmLoaded: false,
    autoConnect: true, autoReconnect: true, centeredCover: true, onlySpectrumAtBottom: true, hideableSettings: true, realMedia, errors};
  fs.writeFileSync(path.join(directory, 'native-results.json'), JSON.stringify(result, null, 2) + '\n'); console.log(JSON.stringify(result, null, 2));
} finally {await browser.close(); backend.close(); await new Promise(resolve => server.close(resolve));}
