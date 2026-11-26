const canvas = document.querySelector('canvas');
const mediaOverlay = document.getElementById?.('media-overlay');
const context = canvas.getContext('2d');
const bridge = window.muse ?? window.chrome?.webview;
const query = new URLSearchParams(location.search);
const preview = !bridge;
const silent = query.get('silent') === '1';
let barCount = 256;
let heights = new Float64Array(barCount);
const previewBands = new Float32Array(256);
const settings = {
  accentColor: '#62D9FF', backgroundColor: '#0B1220', gain: 1, releaseMs: 0,
  displayMode: 'bars', direction: 'up', barCount: 256, barWidth: 70,
  opacity: 100, plotWidth: 84, plotHeight: 72, baseline: 84, showBaseline: false,
};
let bands = previewBands;
let streamId = null;
let previousFrame = -Infinity;
let audioReceivedAt = -Infinity;
let dirty = true;
let mediaBottom = 0;

function measureMedia() {
  if (!mediaOverlay) return;
  const {height, bottom} = mediaOverlay.getBoundingClientRect();
  const clearance = height > 0 ? bottom + 12 : 0;
  if (clearance === mediaBottom) return;
  mediaBottom = clearance;
  dirty = true;
}

function updateSettings(values) {
  for (const key of Object.keys(settings)) {
    if (typeof values[key] === typeof settings[key]) settings[key] = values[key];
  }
  const count = Math.max(16, Math.min(256, Math.round(settings.barCount)));
  if (count !== barCount) {
    barCount = count;
    heights = new Float64Array(barCount);
  }
  document.body.style.backgroundColor = settings.backgroundColor;
  dirty = true;
}

if (bridge) {
  bridge.addEventListener('message', ({ data }) => {
    if (data?.version !== 1) return;
    if (data.type === 'settings' && data.values) updateSettings(data.values);
    if (data.type === 'audio' && Array.isArray(data.bands)) {
      if (data.streamId !== streamId) {
        heights.fill(0);
        dirty = true;
      }
      streamId = data.streamId;
      bands = data.bands;
      audioReceivedAt = performance.now();
    }
  });
  bridge.postMessage({ type: 'ready', version: 1 });
} else if (preview) {
  const color = query.get('accentColor');
  const gain = Number(query.get('gain'));
  if (/^#[a-f0-9]{6}$/i.test(color)) settings.accentColor = color;
  if (gain >= 0.25 && gain <= 2) settings.gain = gain;
}

function resize() {
  const ratio = Math.min(window.devicePixelRatio || 1, 1.5);
  canvas.width = Math.round(canvas.clientWidth * ratio);
  canvas.height = Math.round(canvas.clientHeight * ratio);
  measureMedia();
  dirty = true;
}

function render(time) {
  requestAnimationFrame(render);
  const elapsed = time - previousFrame;
  if (preview && elapsed < 33) return;
  previousFrame = time;

  if (preview && !silent) {
    for (let i = 0; i < previewBands.length; i += 1) {
      const position = i / (previewBands.length - 1);
      const wave = Math.max(0, Math.sin(time / 180 - position * 11.75));
      previewBands[i] = wave * (0.85 - position * 0.564);
    }
  }

  const active = (preview && !silent) || time - audioReceivedAt < 500;
  const width = canvas.width * settings.plotWidth / 100;
  const left = (canvas.width - width) / 2;
  const step = width / barCount;
  const plotTop = Math.min(canvas.height, mediaBottom * canvas.height / Math.max(1, canvas.clientHeight));
  const base = Math.max(plotTop, canvas.height * settings.baseline / 100);
  const plotHeight = canvas.height * settings.plotHeight / 100;
  const release = settings.releaseMs > 0 && active ? Math.exp(-elapsed / settings.releaseMs) : 0;
  for (let i = 0; i < barCount; i += 1) {
    const start = Math.floor(i * bands.length / barCount);
    const end = Math.max(start + 1, Math.floor((i + 1) * bands.length / barCount));
    let peak = 0;
    if (active) for (let band = start; band < end; band += 1) peak = Math.max(peak, bands[band] ?? 0);
    const target = Math.max(Math.min(1, peak * settings.gain), heights[i] * release);
    const height = release > 0 && target < 0.0001 ? 0 : target;
    if (heights[i] !== height) {
      heights[i] = height;
      dirty = true;
    }
  }
  if (!dirty) return;

  dirty = false;
  context.clearRect(0, 0, canvas.width, canvas.height);
  context.fillStyle = settings.accentColor;
  context.strokeStyle = settings.accentColor;
  context.globalAlpha = settings.opacity / 100;
  if (settings.showBaseline) context.fillRect(left, base, width, 1);
  if (settings.direction !== 'down') drawSpectrum(left, step, base, -Math.min(plotHeight, base - plotTop));
  if (settings.direction !== 'up') drawSpectrum(left, step, base, plotHeight);
  context.globalAlpha = 1;
}

function drawSpectrum(left, step, base, scale) {
  const mode = settings.displayMode;
  const path = mode === 'line' || mode === 'area';
  const thickness = step * settings.barWidth / 100;
  if (path) context.beginPath();
  let visible = false;
  for (let i = 0; i < barCount; i += 1) {
    const x = left + (i + 0.5) * step;
    const height = scale * heights[i];
    const y = base + height;
    visible ||= height !== 0;
    if (path) {
      if (i === 0) context.moveTo(x, y);
      else context.lineTo(x, y);
    } else if (height !== 0) {
      if (mode === 'dots') context.fillRect(x - thickness / 2, y, thickness, Math.max(1, thickness));
      else context.fillRect(x - thickness / 2, Math.min(base, y), thickness, Math.abs(height));
    }
  }
  if (!path || !visible) return;
  if (mode === 'line') context.stroke();
  else {
    context.lineTo(left + (barCount - 0.5) * step, base);
    context.lineTo(left + 0.5 * step, base);
    context.closePath();
    context.fill();
  }
}

window.addEventListener('resize', resize);
if (mediaOverlay && typeof ResizeObserver !== 'undefined') new ResizeObserver(measureMedia).observe(mediaOverlay);
resize();
requestAnimationFrame(render);
