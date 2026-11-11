const fs = require('node:fs');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

async function main() {
  const port = process.argv[2] || '9321';
  const runLabel = process.argv[3] || 'iteration6';
  let pages;
  for (let attempt = 0; attempt < 40; ++attempt) {
    try { pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json(); break; }
    catch (error) { if (attempt === 39) throw error; await delay(200); }
  }
  const page = pages.find(value => value.type === 'page' && value.url.includes('rhythm-comparison.html'));
  if (!page) throw new Error('Comparison page not found');
  const socket = new WebSocket(page.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => { socket.onopen = resolve; socket.onerror = reject; });
  let sequence = 0;
  const pending = new Map(), errors = [];
  socket.onmessage = message => {
    const value = JSON.parse(message.data);
    if (value.method === 'Runtime.exceptionThrown') errors.push(value.params);
    if (pending.has(value.id)) { pending.get(value.id)(value); pending.delete(value.id); }
  };
  const send = (method, params = {}) => new Promise(resolve => {
    const id = ++sequence; pending.set(id, resolve); socket.send(JSON.stringify({ id, method, params }));
  });
  const evaluate = async expression => {
    const value = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
    if (value.error || value.result?.exceptionDetails) throw new Error(JSON.stringify(value));
    return value.result.result.value;
  };
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 1700, deviceScaleFactor: 1, mobile: false });
  for (let i = 0; i < 40; ++i) { if (await evaluate('video.readyState>=2')) break; await delay(100); }
  const initial = await evaluate(`({videos:document.querySelectorAll('video').length,audios:document.querySelectorAll('audio').length,selectors:document.querySelectorAll('select').length,canvases:canvases.length,groups:recording.studies.length,duration:video.duration,error:video.error?.message||null,source:video.currentSrc})`);
  if (initial.videos !== 1 || initial.audios !== 0 || initial.selectors !== 0 || initial.canvases !== 3 || initial.duration < 28 || initial.duration > 31 || initial.error) throw new Error(JSON.stringify(initial));
  const verify = async () => {
    const state = await evaluate(`({time:video.currentTime,frame:lastFrame,expectedFrame:Math.min(recording.frames.length-1,Math.floor(video.currentTime*recording.fps)),paused:video.paused,rows:visibleRows.map(i=>recording.variants[i].row),titles:titles.map(t=>t.textContent),names:visibleRows.map(i=>recording.variants[i].name),peaks:outputs.map(o=>o.textContent),expected:visibleRows.map(i=>recording.frames[Math.min(recording.frames.length-1,Math.floor(video.currentTime*recording.fps))][i]).map(row=>'峰高 '+Math.max(...row).toFixed(2))})`);
    if (state.frame !== state.expectedFrame || JSON.stringify(state.peaks) !== JSON.stringify(state.expected) || JSON.stringify(state.titles) !== JSON.stringify(state.names)) throw new Error(JSON.stringify(state));
    return state;
  };
  const seek = async time => {
    await evaluate(`new Promise(resolve=>{video.addEventListener('seeked',()=>requestAnimationFrame(()=>requestAnimationFrame(resolve)),{once:true});video.currentTime=${time};})`);
    return verify();
  };
  const positions = [];
  for (const time of [3, 7, 15, 4.8]) positions.push(await seek(time));
  const groups = [];
  for (let group = 0; group < initial.groups; ++group) {
    const before = await evaluate('({time:video.currentTime,paused:video.paused})');
    await evaluate(`chooseStudy(${group})`);
    const state = await verify();
    if (state.time !== before.time || state.paused !== before.paused) throw new Error('Group switch changed playback');
    const screenshot = await send('Page.captureScreenshot', { format: 'png' });
    fs.writeFileSync(`build/prototype-checks/${runLabel}-group${group}.png`, Buffer.from(screenshot.result.data, 'base64'));
    groups.push(state);
  }
  await evaluate('video.muted=true;video.play()');
  await delay(600);
  const playing = await evaluate('({time:video.currentTime,frame:lastFrame,paused:video.paused})');
  if (playing.paused || playing.time < 5.1 || playing.frame < 204) throw new Error(JSON.stringify(playing));
  const runningSwitch = await evaluate('const beforeSwitch=video.currentTime;chooseStudy(0);({time:video.currentTime,before:beforeSwitch,paused:video.paused})');
  if (runningSwitch.paused || Math.abs(runningSwitch.time - runningSwitch.before) > .05) throw new Error(JSON.stringify(runningSwitch));
  await evaluate('video.pause()');
  await delay(80);
  const stopped = await evaluate('({time:video.currentTime,frame:lastFrame})');
  await delay(350);
  const frozen = await evaluate('({time:video.currentTime,frame:lastFrame})');
  if (JSON.stringify(stopped) !== JSON.stringify(frozen)) throw new Error('Spectrum changed during pause');
  await seek(initial.duration - .15);
  await evaluate('video.play()'); await delay(600); await evaluate('video.pause()');
  const loop = await evaluate('({time:video.currentTime,frame:lastFrame})');
  if (loop.time > 1.5 || loop.frame > 60) throw new Error(JSON.stringify(loop));
  if (errors.length) throw new Error(JSON.stringify(errors));
  const result = { initial, positions, groups, playing, runningSwitch, frozen, loop, errors: errors.length };
  fs.writeFileSync(`build/research/rhythm-motion/${runLabel}-browser-results.json`, JSON.stringify(result, null, 2));
  console.log(JSON.stringify(result));
  await send('Browser.close'); socket.close();
}

main().catch(error => { console.error(error); process.exitCode = 1; });
