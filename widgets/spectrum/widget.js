const bridge = window.muse ?? window.chrome?.webview;
const query = new URLSearchParams(location.search);
const preview = !bridge, silent = query.get('silent') === '1';
const root = document.documentElement;
const canvas = document.querySelector('#spectrum');
const settings = {...window.museWidgetDefaults};
const stats = window.museWidgetStats = {frames:0, drawMs:0, maxDrawMs:0};
let bands = [], streamId = '', levels = new Float64Array(settings.barCount);
let beatPulse = 0, onsetPulse = 0;
let hubLight = false, frame = 0, dirty = true, lastRealtimePaint = -Infinity, receivedAt = -Infinity;
let clockTime = 0, audioPendingStamp = false, hostIdle = false, previewLastTime = null;
let offlineQueue = Promise.resolve();
let width = 0, height = 0, ratio = 1, settingsSignature = '';
let renderPadding = 0, requestedPadding = -1, hostViewport = false;
const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
const gpu = window.museWidgetRenderer = new window.MuseSpectrumGpu(canvas, () => {dirty = true; invalidate();});
const artistic = new window.MuseSpectrumArtistic();
stats.renderer = gpu.info;
if (preview) root.dataset.preview = '';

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
function resize() {
  const rect = canvas.getBoundingClientRect();
  const nextRatio = Math.min(devicePixelRatio || 1, settings.pixelRatio);
  const changed = width !== rect.width || height !== rect.height || ratio !== nextRatio;
  width = rect.width; height = rect.height; ratio = nextRatio;
  const w = Math.max(1, Math.round(width * ratio)), h = Math.max(1, Math.round(height * ratio));
  if (canvas.width !== w || canvas.height !== h) {
    canvas.width = w; canvas.height = h;
  }
  if (changed) { dirty = true; invalidate(); }
}
function applyTheme() {
  const light = settings.theme === 'hub' ? hubLight : settings.theme === 'light';
  root.dataset.theme = light ? 'light' : 'dark';
  if (settings.spectrumPalette === 'theme') { dirty = true; invalidate(); }
}
function updateRenderPadding() {
  const padding = settings.showSpectrum && settings.bloomStrength > 0
    ? Math.ceil(16 + 3 * settings.bloomRadius + 12 * Math.sqrt(settings.bloomStrength / 100)) : 0;
  if (preview) renderPadding = padding;
  else if (requestedPadding !== padding) {
    requestedPadding = padding;
    bridge.postMessage({type: 'renderPadding', version: 1, padding});
  }
  const radial = settings.spectrumLayout === 'radial' && settings.visualStyle === 'classic';
  root.style.setProperty('--preview-width', ((radial ? settings.ringWindowWidth : settings.windowWidth) + 2 * renderPadding) + 'px');
  root.style.setProperty('--preview-height', ((radial ? settings.ringWindowHeight : settings.windowHeight) + 2 * renderPadding) + 'px');
}
function applySettings(values) {
  for (const item of window.museWidgetSchema) {
    const value = values[item.key];
    if (item.type === 'number' && Number.isFinite(value)) settings[item.key] = clamp(value, item.min, item.max);
    else if (item.type === 'boolean' && typeof value === 'boolean') settings[item.key] = value;
    else if (item.type === 'color' && /^#[a-f0-9]{6}$/i.test(value)) settings[item.key] = value;
    else if (item.type === 'select' && item.options.some(option => option.value === value)) settings[item.key] = value;
  }
  const signature = JSON.stringify(settings);
  if (signature === settingsSignature) return;
  settingsSignature = signature;
  const count = Math.round(settings.barCount);
  if (levels.length !== count) levels = new Float64Array(count);
  updateRenderPadding();
  applyTheme(); resize(); dirty = true; invalidate();
}
function receiveAudio(data) {
  const changed = streamId !== data.streamId || bands.length !== data.bands.length || data.bands.some((v, i) => v !== bands[i]);
  if (streamId !== data.streamId) {
    levels.fill(0);
    artistic.reset();
    dirty = true;
  }
  streamId = data.streamId;
  bands = data.bands;
  beatPulse = Math.max(beatPulse, clamp(Number(data.beatPulse) || 0, 0, 1));
  onsetPulse = Math.max(onsetPulse, clamp(Number(data.onsetPulse) || 0, 0, 1));
  audioPendingStamp = true;
  if (changed && settings.showSpectrum) invalidate();
}
function frequencyIndex(index) {
  const count = levels.length;
  const unique = settings.spectrumMirror ? Math.ceil(count / 2) : count;
  const radial = settings.spectrumLayout === 'radial' && settings.visualStyle === 'classic';
  let group = !settings.spectrumMirror ? index : radial
    ? Math.min(index, count - 1 - index) : Math.floor(Math.abs(index - (count - 1) / 2));
  if (settings.frequencyReverse) group = unique - 1 - group;
  return {group, unique};
}
function updateLevels(elapsed, active) {
  const decay = active && settings.spectrumReleaseMs > 0 ? Math.exp(-Math.min(elapsed, 1000) / settings.spectrumReleaseMs) : 0;
  let falling = false;
  for (let i = 0; i < levels.length; i++) {
    const {group, unique} = frequencyIndex(i);
    let peak = 0;
    if (active && settings.showSpectrum && bands.length > 0) {
      if (bands.length < unique && bands.length > 1) {
        const pos = (group * (bands.length - 1)) / Math.max(1, unique - 1);
        const lo = Math.floor(pos);
        const hi = Math.min(bands.length - 1, lo + 1);
        const frac = pos - lo;
        peak = (Number(bands[lo]) || 0) * (1 - frac) + (Number(bands[hi]) || 0) * frac;
      } else {
        const low = Math.floor(group * bands.length / unique);
        const high = Math.max(low + 1, Math.floor((group + 1) * bands.length / unique));
        for (let j = low; j < high; j++) peak = Math.max(peak, Number(bands[j]) || 0);
      }
    }
    const scaled = peak * settings.spectrumGain;
    const limited = scaled <= 0 ? 0 : scaled <= 0.68 ? scaled : 0.68 + 0.32 * ((scaled - 0.68) / (0.32 + (scaled - 0.68)));
    const target = Math.pow(limited, settings.amplitudeCurve);
    let value = Math.max(target, levels[i] * decay);
    if (Math.abs(value - target) < 0.0001) value = target;
    falling ||= value > target;
    if (levels[i] !== value) { levels[i] = value; dirty = true; }
  }
  return falling;
}
function geometry() {
  const contentWidth = Math.max(1, width - 2 * renderPadding);
  const contentHeight = Math.max(1, height - 2 * renderPadding);
  const guard = settings.padding + Math.max(settings.lineWidth, settings.baselineWidth);
  const padding = Math.min(guard, Math.min(contentWidth, contentHeight) / 2 - 0.5);
  const left = renderPadding + padding, top = renderPadding + padding;
  const w = Math.max(1, contentWidth - padding * 2), h = Math.max(1, contentHeight - padding * 2);
  const box = {boxX: left, boxY: top, boxW: w, boxH: h};
  if (settings.spectrumLayout === 'radial' && settings.visualStyle === 'classic') {
    const cx = left + w * settings.ringX / 100, cy = top + h * settings.ringY / 100;
    const outer = Math.max(0.5, Math.min(cx - left, width - left - cx, cy - top, height - top - cy));
    const radius = outer * settings.ringRadius / 100;
    const direction = settings.ringDirection;
    const inward = Math.max(0, radius - Math.max(2, settings.lineWidth / 2 + 1)), outward = outer - radius;
    const amplitude = (direction === 'both' ? Math.min(inward, outward) : direction === 'in' ? inward : outward) * settings.spectrumHeight / 100;
    return {
      layout: 'radial', cx, cy, radius, outer, direction, amplitude,
      hole: direction === 'out' ? radius : radius - amplitude,
      rotation: settings.ringRotation * Math.PI / 180 - Math.PI / 2,
      padding, width, height, ...box
    };
  }
  const direction = settings.linearDirection;
  const span = w * settings.plotWidth / 100;
  const base = top + h * (direction === 'both' ? settings.bidirectionalBaseline : settings.baseline) / 100;
  const up = base - top, down = height - top - base;
  const amplitude = (direction === 'both' ? Math.min(up, down) : direction === 'up' ? up : down) * settings.spectrumHeight / 100;
  return {layout: 'linear', x: (width - span) / 2, span, base, direction, amplitude, padding, width, height, ...box};
}
function palette() {
  const light = root.dataset.theme === 'light';
  let colors = settings.spectrumPalette === 'theme'
    ? light ? ['#445EB3', '#067D82'] : ['#98AAFF', '#7EE7D0']
    : [settings.spectrumColor, settings.spectrumEndColor];
  if (settings.spectrumPalette === 'solid') colors[1] = colors[0];
  return settings.frequencyReverse ? colors.reverse() : colors;
}
function paint(artState = null) {
  const g = geometry();
  window.museWidgetGeometry = g;
  if (settings.visualStyle === 'classic') {
    if (!gpu.draw(g, levels, settings, palette())) return;
  } else if (settings.visualStyle === 'ink-mist') {
    const ok = gpu.drawInkMist(g, levels, settings, {
      time: clockTime,
      presence: artState ? artState.presence : artistic.presence,
      energy: artState ? artState.avgEnergy : 0,
      beat: beatPulse,
      peaks: artistic.peaks,
      transients: artistic.transients,
      smooths: artistic.smooths
    });
    if (!ok) return;
  } else if (settings.visualStyle === 'iridescent-veil' || settings.visualStyle === 'prism-caustics') {
    const ok = gpu.drawVolumetric(g, levels, settings, {
      time: clockTime,
      presence: artState ? artState.presence : artistic.presence,
      energy: artState ? artState.avgEnergy : 0,
      beat: beatPulse,
      halos: artistic.halos,
      peaks: artistic.peaks,
      transients: artistic.transients,
      smooths: artistic.smooths
    });
    if (!ok) return;
  } else {
    const hasContent = artistic.render2D(g, levels, settings, clockTime, beatPulse, ratio);
    if (!gpu.drawCanvasSource(artistic.canvas, g, settings, hasContent)) return;
  }
  stats.frames++;
}
function step(timestamp, delta, mode = 'realtime', warmup = false) {
  const offline = mode === 'offline';
  clockTime = timestamp;
  if (audioPendingStamp) {
    receivedAt = timestamp;
    audioPendingStamp = false;
  }
  let elapsed = Math.max(0, Number(delta) || 0);
  if (!offline) {
    const limit = Number(settings.frameRate);
    if (Number.isFinite(limit) && limit > 0) {
      const interval = 1 / limit - (preview ? 0.0005 : 0.003);
      const since = timestamp - lastRealtimePaint;
      if (lastRealtimePaint !== -Infinity && since < interval) {
        if (preview) invalidate();
        return;
      }
      if (lastRealtimePaint !== -Infinity) elapsed = Math.max(0, since);
    } else if (lastRealtimePaint !== -Infinity) {
      elapsed = Math.max(0, timestamp - lastRealtimePaint);
    }
  }
  lastRealtimePaint = timestamp;
  const dtMs = Math.min(elapsed, 0.2) * 1000;
  const dtSec = dtMs / 1000;

  if (preview && !silent && settings.showSpectrum) {
    bands = Array.from({length: 256}, (_, i) => {
      const p = i / 255;
      return (0.08 + 0.72 * Math.pow(Math.max(0, Math.sin(p * 13 - timestamp / 0.85)), 6)) * (1 - 0.62 * p);
    });
    beatPulse = Math.pow(Math.max(0, Math.sin(timestamp * 2.4)), 8);
    onsetPulse = Math.pow(Math.max(0, Math.sin(timestamp * 4.8 + 0.3)), 10) * 0.8;
  }
  if (!preview && !offline && bands.length && timestamp - receivedAt >= 0.505) {
    bands = [];
    dirty = true;
  }
  const active = (preview && !silent) || (bands.length > 0 && (offline || timestamp - receivedAt < 0.505));
  const falling = updateLevels(dtMs, active);

  let artState = null;
  if (settings.visualStyle !== 'classic') {
    artState = artistic.stepState(dtSec, levels, beatPulse, onsetPulse, settings, active);
    if (artState.stillMoving) dirty = true;
  }
  if (!preview) {
    beatPulse *= Math.exp(-dtMs / 180);
    onsetPulse *= Math.exp(-dtMs / 140);
  }

  if (!warmup && dirty) {
    dirty = false;
    paint(artState);
    if (offline && gpu.gl) gpu.gl.flush();
  }
  if (preview) {
    if ((!silent && settings.showSpectrum) || falling || dirty || (artState && artState.stillMoving)) invalidate();
  } else if (!offline) {
    const needsClock = falling || dirty || (artState && artState.stillMoving) || (bands.length > 0 && timestamp - receivedAt < 0.505);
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
new ResizeObserver(resize).observe(canvas);
window.addEventListener('resize', resize);
window.addEventListener('visibilitychange', () => { if (!document.hidden) { dirty = true; invalidate(); } });
if (bridge) {
  bridge.addEventListener('message', ({data}) => {
    if (data?.type === 'theme') { hubLight = Boolean(data.light); applyTheme(); return; }
    if (data?.version !== 1) return;
    if (data.type === 'viewport' && Number.isInteger(data.renderPadding) && data.renderPadding >= 0 && data.renderPadding <= 256) {
      const changed = !hostViewport || renderPadding !== data.renderPadding;
      if (!hostViewport) { hostViewport = true; requestedPadding = -1; }
      renderPadding = data.renderPadding;
      updateRenderPadding();
      if (changed) { resize(); dirty = true; invalidate(); }
    } else if (data.type === 'settings' && data.values) applySettings(data.values);
    else if (data.type === 'audio' && Array.isArray(data.bands)) receiveAudio(data);
    else if (data.type === 'frame' && Number.isFinite(data.timestamp) && Number.isFinite(data.delta)) {
      if (data.mode === 'offline') {
        const frameIndex = data.frameIndex;
        const ts = data.timestamp;
        const dt = data.delta;
        const warmup = Boolean(data.warmup);
        offlineQueue = offlineQueue.then(async () => {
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
  for (const item of window.museWidgetSchema) {
    if (!query.has(item.key)) continue;
    const value = query.get(item.key);
    values[item.key] = item.type === 'number' ? Number(value) : item.type === 'boolean' ? value === 'true' || value === '1' : value;
  }
  applySettings(values);
}
applySettings({});
