const canvas = document.querySelector('#spectrum');
const mediaOverlay = document.querySelector('#media-overlay');
const context = canvas.getContext('2d');
const bridge = window.muse ?? window.chrome?.webview;
const query = new URLSearchParams(location.search);
const preview = !bridge;
const silent = query.get('silent') === '1';
const settings = {...window.museWallpaperDefaults};
const stats = window.museSceneStats;
let barCount = settings.barCount;
let heights = new Float64Array(barCount);
const previewBands = new Float32Array(256);
let bands = preview ? previewBands : [];
let streamId = null, clockTime = 0, lastRealtimeFrame = -Infinity, audioReceivedAt = -Infinity;
let audioPendingStamp = false, hostIdle = false, previewLastTime = null;
let dirty = true, mediaBottom = 0, frame = 0, pixelRatio = 1;
let settingsSignature = '';
let offlineQueue = Promise.resolve();
const layer = document.createElement('canvas');
const ink = layer.getContext('2d');
let tones = [settings.accentColor, settings.spectrumEndColor];
const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
function notifyHostActive() {
  if (!bridge || !hostIdle) return;
  hostIdle = false;
  bridge.postMessage({type: 'frameClock', version: 1, idle: false});
}
function notifyHostIdle() {
  if (!bridge || hostIdle) return;
  hostIdle = true;
  bridge.postMessage({type: 'frameClock', version: 1, idle: true});
}
function invalidate() {
  if (bridge) {
    notifyHostActive();
    return;
  }
  if (!frame && !document.hidden) frame = requestAnimationFrame(previewTick);
}
function measureMedia() {
  const visible = [...mediaOverlay.children].some(item => !item.hidden);
  mediaOverlay.hidden = !visible;
  const scale = clamp(Math.min(innerWidth / 1920, innerHeight / 1080), .7, 1.6) * settings.mediaScale / 100;
  document.documentElement.style.setProperty('--scene-scale', scale);
  const safe = clamp(Math.min(innerWidth, innerHeight) * .035, 16, 48);
  mediaOverlay.style.width = Math.min(innerWidth - safe * 2, innerWidth * settings.mediaWidth / 100) + 'px';
  const bounds = mediaOverlay.getBoundingClientRect();
  const x = clamp(innerWidth * settings.mediaX / 100, safe + bounds.width / 2, innerWidth - safe - bounds.width / 2);
  const y = clamp(innerHeight * settings.mediaY / 100, safe + bounds.height / 2, innerHeight - safe - bounds.height / 2);
  mediaOverlay.style.left = x + 'px'; mediaOverlay.style.top = y + 'px';
  const bottom = visible ? y + bounds.height / 2 + 24 * scale : 0;
  if (Math.abs(bottom - mediaBottom) > .25) { mediaBottom = bottom; dirty = true; invalidate(); }
}
function updateSettings(values) {
  const mirrored = settings.spectrumMirror;
  for (const item of window.museWallpaperSchema) {
    const value = values[item.key];
    if (item.type === 'number' && Number.isFinite(value)) settings[item.key] = clamp(value, item.min, item.max);
    else if (item.type === 'boolean' && typeof value === 'boolean') settings[item.key] = value;
    else if (item.type === 'color' && /^#[a-f0-9]{6}$/i.test(value)) settings[item.key] = value;
    else if (item.type === 'select' && item.options.some(option => option.value === value)) settings[item.key] = value;
  }
  const signature = JSON.stringify(settings);
  if (signature === settingsSignature) return;
  settingsSignature = signature;
  const count = clamp(Math.round(settings.barCount), 16, 256);
  if (count !== barCount) { barCount = count; heights = new Float64Array(count); }
  if (mirrored !== settings.spectrumMirror) heights.fill(0);
  const style = document.documentElement.style;
  for (const key of ['coverSize','coverRadius','coverGap','mediaGap','titleSize','subtitleSize','lyricSize','titleColor','subtitleColor','lyricColor']) {
    style.setProperty('--' + key.replace(/[A-Z]/g, letter => '-' + letter.toLowerCase()), settings[key]);
  }
  style.setProperty('--text-align', settings.mediaTextAlign);
  document.body.style.backgroundColor = settings.backgroundColor;
  window.museAmbient.configure(settings);
  resize();
  dirty = true; invalidate();
  window.dispatchEvent(new CustomEvent('muse:settings', {detail: settings}));
}
function receiveAudio(data) {
  const changed = streamId !== data.streamId || bands.length !== data.bands.length || data.bands.some((v, i) => v !== bands[i]);
  if (streamId !== data.streamId) { heights.fill(0); dirty = true; }
  streamId = data.streamId; bands = data.bands; audioPendingStamp = true;
  if (changed) invalidate();
}
function resize() {
  pixelRatio = Math.min(window.devicePixelRatio || 1, settings.pixelRatio);
  const width = Math.round(canvas.clientWidth * pixelRatio), height = Math.round(canvas.clientHeight * pixelRatio);
  const changed = canvas.width !== width || canvas.height !== height;
  if (canvas.width !== width) canvas.width = width;
  if (canvas.height !== height) canvas.height = height;
  measureMedia();
  if (changed) {dirty = true; invalidate();}
}
function drawSpectrum(base, step, scale, pad) {
  const mode = settings.displayMode, path = mode === 'line' || mode === 'area';
  const span = Math.max(.5, step * settings.barWidth / 100), radius = settings.spectrumRadius * pixelRatio;
  if (path || radius) ink.beginPath();
  let visible = false;
  for (let i = 0; i < barCount; i++) {
    const x = pad + (i + .5) * step, h = scale * heights[i], y = base + h;
    visible ||= h !== 0;
    if (path) { if (!i) ink.moveTo(x, y); else ink.lineTo(x, y); }
    else if (h !== 0) {
      const height = mode === 'dots' ? Math.max(pixelRatio, span) : Math.abs(h);
      const top = mode === 'dots' ? y : Math.min(base, y);
      if (radius) ink.roundRect(x - span / 2, top, span, height, Math.min(radius, span / 2, height / 2));
      else ink.fillRect(x - span / 2, top, span, height);
    }
  }
  if (!visible) return;
  if (!path) {
    if (radius) ink.fill();
    return;
  }
  ink.lineWidth = settings.spectrumLineWidth * pixelRatio; ink.lineJoin = 'round';
  if (mode === 'line') ink.stroke();
  else { ink.lineTo(pad + (barCount - .5) * step, base); ink.lineTo(pad + .5 * step, base); ink.closePath(); ink.fill(); }
}
function step(timestamp, delta, mode = 'realtime', warmup = false) {
  const offline = mode === 'offline';
  clockTime = timestamp;
  if (audioPendingStamp) {
    audioReceivedAt = timestamp;
    audioPendingStamp = false;
  }
  let elapsed = Math.max(0, Number(delta) || 0);
  if (!offline) {
    const interval = 1 / Number(settings.frameRate) - (preview ? 0.0005 : 0.003);
    const since = timestamp - lastRealtimeFrame;
    if (lastRealtimeFrame !== -Infinity && since < interval) {
      if (preview) invalidate();
      return;
    }
    if (lastRealtimeFrame !== -Infinity) elapsed = Math.max(0, since);
  }
  lastRealtimeFrame = timestamp;
  const ambientMoving = window.museAmbient.step(timestamp, elapsed, warmup);
  const lyricsMoving = window.museNowPlaying ? window.museNowPlaying.step(timestamp, warmup) : false;
  if (preview && !silent) {
    for (let i = 0; i < previewBands.length; i++) {
      const p = i / 255;
      previewBands[i] = (.06 + .66 * Math.pow(Math.max(0, Math.sin(p * 18 - timestamp / .9)), 6)) * (.22 + .7 * Math.pow(Math.sin(p * Math.PI), 2));
    }
  }
  if (!preview && !offline && bands.length && timestamp - audioReceivedAt >= 0.505) {
    bands = [];
    dirty = true;
  }
  const fresh = (preview && !silent) || offline || timestamp - audioReceivedAt < 0.505;
  const active = fresh && ((preview && !silent) || bands.length > 0);
  const decay = settings.releaseMs > 0 && fresh ? Math.exp(-Math.min(elapsed, 1) * 1000 / settings.releaseMs) : 0;
  let falling = false;
  for (let i = 0; i < barCount; i++) {
    const unique = settings.spectrumMirror ? Math.ceil(barCount / 2) : barCount;
    const group = settings.spectrumMirror ? Math.floor(Math.abs(i - (barCount - 1) / 2)) : i;
    const low = Math.floor(group * bands.length / unique), high = Math.max(low + 1, Math.floor((group + 1) * bands.length / unique));
    let peak = 0;
    if (active) for (let j = low; j < high; j++) peak = Math.max(peak, Number(bands[j]) || 0);
    const scaled = peak * settings.gain;
    const target = scaled <= 0 ? 0 : scaled <= 0.68 ? scaled : 0.68 + 0.32 * ((scaled - 0.68) / (0.32 + (scaled - 0.68)));
    let value = Math.max(target, heights[i] * decay);
    if (Math.abs(value - target) < .0001) value = target;
    falling ||= value > target;
    if (heights[i] !== value) { heights[i] = value; dirty = true; }
  }
  if (!warmup && dirty) {
    dirty = false;
    const width = canvas.width * settings.plotWidth / 100;
    const base = clamp(canvas.height * settings.baseline / 100, 0, canvas.height);
    const up = Math.max(0, Math.min(canvas.height * settings.plotHeight / 100, base - mediaBottom * pixelRatio));
    const down = Math.max(0, Math.min(canvas.height * settings.plotHeight / 100, canvas.height - base));
    const topHeight = settings.direction === 'down' ? 0 : up;
    const bottomHeight = settings.direction === 'up' ? 0 : down;
    const pad = Math.ceil(10 * pixelRatio);
    const w = Math.ceil(width + pad * 2), h = Math.ceil(topHeight + bottomHeight + pad * 2 + 1);
    if (layer.width !== w) layer.width = w;
    if (layer.height !== h) layer.height = h;
    ink.clearRect(0, 0, w, h);
    const colors = settings.spectrumPalette === 'artwork' ? tones : [settings.accentColor, settings.spectrumPalette === 'solid' ? settings.accentColor : settings.spectrumEndColor];
    const brush = ink.createLinearGradient(pad, 0, pad + width, 0);
    if (settings.spectrumMirror) {
      brush.addColorStop(0,colors[1]); brush.addColorStop(.5,colors[0]); brush.addColorStop(1,colors[1]);
    } else {brush.addColorStop(0, colors[0]); brush.addColorStop(1, colors[1]);}
    ink.fillStyle = ink.strokeStyle = brush; ink.globalAlpha = settings.opacity / 100;
    const localBase = pad + topHeight;
    if (settings.showBaseline) { ink.globalAlpha *= .2; ink.fillRect(pad, localBase, width, pixelRatio); ink.globalAlpha = settings.opacity / 100; }
    if (settings.direction !== 'down') drawSpectrum(localBase, width / barCount, -up, pad);
    if (settings.direction !== 'up') drawSpectrum(localBase, width / barCount, down, pad);
    context.clearRect(0, 0, canvas.width, canvas.height);
    const x = (canvas.width - width) / 2 - pad, y = base - topHeight - pad;
    if (settings.spectrumGlow > 0) {
      context.filter = `blur(${4 * pixelRatio}px)`; context.globalAlpha = settings.spectrumGlow / 100 * .65;
      context.drawImage(layer, x, y); context.filter = 'none'; context.globalAlpha = 1;
    }
    context.drawImage(layer, x, y);
    if (settings.spectrumMirror) {
      const half = Math.floor(canvas.width / 2);
      context.clearRect(canvas.width-half,0,half,canvas.height);
      context.save(); context.translate(canvas.width,0); context.scale(-1,1);
      context.drawImage(canvas,0,0,half,canvas.height,0,0,half,canvas.height);
      context.restore();
    }
    stats.spectrumFrames++;
  }
  if (preview) {
    if (!silent || falling || ambientMoving || lyricsMoving || dirty) invalidate();
  } else if (!offline) {
    const needsClock = ambientMoving || lyricsMoving || falling || dirty || (bands.length > 0 && timestamp - audioReceivedAt < 0.505);
    if (!needsClock) notifyHostIdle();
    else hostIdle = false;
  }
}
function previewTick(ms) {
  frame = 0;
  const timestamp = ms / 1000;
  const delta = previewLastTime === null ? 0 : Math.min(0.1, Math.max(0, timestamp - previewLastTime));
  previewLastTime = timestamp;
  step(timestamp, delta, 'realtime');
}
function commitOfflineFrame() {
  if (document.hidden) return Promise.resolve();
  return new Promise(resolve => requestAnimationFrame(resolve));
}
window.addEventListener('resize', resize);
window.addEventListener('muse:palette', event => { tones = event.detail; if (settings.spectrumPalette === 'artwork') {dirty = true; invalidate();} });
window.addEventListener('muse:activity', () => invalidate());
window.addEventListener('visibilitychange', () => { if (!document.hidden) {dirty = true; invalidate();} });
new ResizeObserver(measureMedia).observe(mediaOverlay);
if (bridge) {
  bridge.addEventListener('message', ({data}) => {
    if (data?.version !== 1) return;
    if (data.type === 'settings' && data.values) updateSettings(data.values);
    else if (data.type === 'audio' && Array.isArray(data.bands)) receiveAudio(data);
    else if (data.type === 'frame' && Number.isFinite(data.timestamp) && Number.isFinite(data.delta)) {
      if (data.mode === 'offline') {
        const frameIndex = data.frameIndex;
        const ts = data.timestamp;
        const dt = data.delta;
        const warmup = Boolean(data.warmup);
        offlineQueue = offlineQueue.then(async () => {
          if (!warmup) await Promise.all([window.museAmbient.whenReady(), window.museNowPlaying?.whenReady()]);
          step(ts, dt, 'offline', warmup);
          if (!warmup) await commitOfflineFrame();
          if (Number.isInteger(frameIndex)) bridge.postMessage({type: 'frameDone', version: 1, frameIndex});
        });
      } else if (!document.hidden) {
        step(data.timestamp, data.delta, 'realtime');
      }
    }
  });
  bridge.postMessage({type: 'ready', version: 1, capabilities: {frameClock: true, parallelSlice: true}});
} else {
  const values = {};
  for (const item of window.museWallpaperSchema) {
    if (!query.has(item.key)) continue;
    const text = query.get(item.key);
    values[item.key] = item.type === 'number' ? Number(text) : item.type === 'boolean' ? text === 'true' || text === '1' : text;
  }
  updateSettings(values);
}
updateSettings({});
