const bridge = window.muse ?? window.chrome?.webview;
const title = document.querySelector('#title');
const artist = document.querySelector('#artist');
const cover = document.querySelector('#cover');
const artwork = document.querySelector('.art');
const player = document.querySelector('.player');
const lyrics = document.querySelector('#lyrics');
const lyric = document.querySelector('#lyric');
const nextLyric = document.querySelector('#next-lyric');
const canvas = document.querySelector('#spectrum');
const context = canvas.getContext('2d');
const root = document.documentElement;

const settings = {
  padding: 7, trackGap: 8, rowGap: 4, textAlign: 'left',
  showCover: true, coverSize: 44, coverRadius: 8, showArtist: true, showAlbum: false,
  titleSize: 15, subtitleSize: 12, showLyrics: true, lyricLines: 'single', lyricSize: 12, lyricsOffsetMs: 0,
  showSpectrum: true, spectrumMode: 'bars', barCount: 44, barWidth: 55, lineWidth: 1.5,
  spectrumGain: 1, spectrumReleaseMs: 0, spectrumHeight: 100, spectrumOpacity: 92,
  spectrumPalette: 'theme', spectrumColor: '#98AAFF', spectrumEndColor: '#7EE7D0',
  theme: 'hub', customColors: false, backgroundColor: '#171C29', textColor: '#F1F4FF', mutedColor: '#AAB5CB',
};
const layoutProperties = {
  padding: '--padding', trackGap: '--track-gap', rowGap: '--row-gap', coverSize: '--cover-size',
  coverRadius: '--cover-radius', titleSize: '--title-size', subtitleSize: '--subtitle-size', lyricSize: '--lyric-size',
};
const sampleColors = {backgroundColor: '--surface', textColor: '--text', mutedColor: '--muted'};
let track = {};
let timeline;
let cues = [];
let lyricTimer;
let bands = [];
let levels = new Float32Array(settings.barCount);
let streamId;
let awaitingFrame = false;
let lastPaint = -Infinity;
let hubLight = false;
let light = false;

function renderTrack() {
  title.textContent = track.title || '暂无曲目';
  const byline = [settings.showArtist && track.artist, settings.showAlbum && track.album].filter(Boolean).join(' · ');
  artist.textContent = byline;
  artist.hidden = !byline;
  artwork.hidden = !settings.showCover;
  player.classList.toggle('without-cover', !settings.showCover);
  const image = settings.showCover && /^data:image\/(png|jpeg);base64,/.test(track.cover ?? '') ? track.cover : '';
  if (image) {
    if (cover.getAttribute('src') !== image) {
      cover.hidden = true;
      cover.src = image;
    }
  } else {
    cover.removeAttribute('src');
    cover.hidden = true;
  }
}

cover.addEventListener('load', () => { cover.hidden = false; });
cover.addEventListener('error', () => { cover.hidden = true; });

function parseLrc(body) {
  const offset = Number(body.match(/\[offset\s*:\s*([+-]?\d+)\]/i)?.[1] ?? 0) / 1000;
  const result = [];
  for (const row of body.split(/\r?\n/)) {
    const stamps = [...row.matchAll(/\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g)];
    if (!stamps.length) continue;
    const last = stamps.at(-1);
    const words = row.slice(last.index + last[0].length).trim();
    for (const [, minute, second, fraction] of stamps) {
      const time = Number(minute) * 60 + Number(second) + Number('0.' + (fraction || '0')) + offset;
      result.push({time, words});
    }
  }
  return result.sort((a, b) => a.time - b.time);
}

function setLyricText(current, next = '') {
  if (lyric.textContent !== current) lyric.textContent = current;
  if (nextLyric.textContent !== next) nextLyric.textContent = next;
  lyrics.hidden = !current;
  nextLyric.hidden = !next;
}

function renderLyrics() {
  clearTimeout(lyricTimer);
  if (!settings.showLyrics || !cues.length || !Number.isFinite(timeline?.position)) {
    setLyricText('');
    return;
  }
  const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
  const duration = timeline.duration > 0 ? timeline.duration : Infinity;
  const now = Math.min(duration, Math.max(0, timeline.position + (performance.now() - timeline.received) * rate / 1000));
  const advance = settings.lyricsOffsetMs / 1000;
  const position = now + advance;
  let start = 0;
  let end = cues.length;
  while (start < end) {
    const middle = (start + end) >>> 1;
    if (cues[middle].time <= position) start = middle + 1;
    else end = middle;
  }
  const current = cues[start - 1]?.words ?? '';
  const upcoming = cues[start];
  setLyricText(current, current && settings.lyricLines === 'next' ? upcoming?.words ?? '' : '');
  if (rate > 0 && upcoming && upcoming.time <= duration + advance) {
    const timeout = Math.max(16, Math.min(2147483647, (upcoming.time - position) * 1000 / rate));
    lyricTimer = setTimeout(renderLyrics, timeout);
  }
}

function invalidate() {
  if (awaitingFrame || !settings.showSpectrum) return;
  awaitingFrame = true;
  requestAnimationFrame(draw);
}

function applyTheme() {
  light = settings.theme === 'hub' ? hubLight : settings.theme === 'light';
  root.dataset.theme = light ? 'light' : 'dark';
  for (const [key, property] of Object.entries(sampleColors)) {
    root.style.setProperty(property, settings.customColors ? settings[key] : '');
  }
  invalidate();
}

function applySettings(values) {
  Object.assign(settings, values);
  for (const [key, property] of Object.entries(layoutProperties)) {
    root.style.setProperty(property, settings[key] + 'px');
  }
  root.style.setProperty('--text-align', settings.textAlign);
  canvas.hidden = !settings.showSpectrum;
  const count = Math.round(settings.barCount);
  if (levels.length !== count) levels = new Float32Array(count);
  applyTheme();
  renderTrack();
  renderLyrics();
}

function spectrumBrush(width, height) {
  if (settings.spectrumPalette === 'solid') return settings.spectrumColor;
  const gradient = context.createLinearGradient(0, height, width, 0);
  if (settings.spectrumPalette === 'theme') {
    gradient.addColorStop(0, light ? '#445eb3' : '#98aaff');
    gradient.addColorStop(1, light ? '#067d82' : '#7ee7d0');
  } else {
    gradient.addColorStop(0, settings.spectrumColor);
    gradient.addColorStop(1, settings.spectrumEndColor);
  }
  return gradient;
}

function updateLevels(elapsed) {
  let falling = false;
  const decay = settings.spectrumReleaseMs > 0 ? Math.exp(-elapsed / settings.spectrumReleaseMs) : 0;
  for (let i = 0; i < levels.length; ++i) {
    const low = Math.floor(i * bands.length / levels.length);
    const high = Math.ceil((i + 1) * bands.length / levels.length);
    let target = 0;
    for (let bin = low; bin < high; ++bin) target = Math.max(target, Number(bands[bin]) || 0);
    target = Math.pow(Math.min(target * settings.spectrumGain, 1), 0.65);
    const distance = Math.max(0, levels[i] - target) * decay;
    if (distance > 0.002) falling = true;
    levels[i] = distance > 0.002 ? target + distance : target;
  }
  return falling;
}

function drawBars(width, height, plotHeight) {
  const step = width / levels.length;
  const span = Math.max(1, Math.floor(step * settings.barWidth / 100));
  for (let i = 0; i < levels.length; ++i) {
    const bar = Math.round(1 + levels[i] * plotHeight);
    context.fillRect(Math.round(i * step + (step - span) / 2), height - bar, span, bar);
  }
}

function drawLine(width, height, plotHeight, scale, opacity) {
  context.beginPath();
  context.moveTo(0, height - 1 - levels[0] * plotHeight);
  for (let i = 1; i < levels.length; ++i) {
    context.lineTo(i * (width - 1) / (levels.length - 1), height - 1 - levels[i] * plotHeight);
  }
  context.lineWidth = settings.lineWidth * scale;
  context.lineJoin = 'round';
  context.stroke();
  if (settings.spectrumMode === 'area') {
    context.lineTo(width - 1, height);
    context.lineTo(0, height);
    context.closePath();
    context.globalAlpha = opacity * 0.28;
    context.fill();
  }
}

function draw(now) {
  if (!settings.showSpectrum) {
    awaitingFrame = false;
    return;
  }
  const elapsed = now - lastPaint;
  if (elapsed < 27) {
    requestAnimationFrame(draw);
    return;
  }
  awaitingFrame = false;
  lastPaint = now;
  const scale = Math.min(devicePixelRatio, 1.5);
  const width = Math.round(canvas.clientWidth * scale);
  const height = Math.round(canvas.clientHeight * scale);
  if (canvas.width !== width) canvas.width = width;
  if (canvas.height !== height) canvas.height = height;
  if (!width || !height) return;
  const falling = updateLevels(elapsed);
  const opacity = settings.spectrumOpacity / 100;
  const plotHeight = (height - 1) * settings.spectrumHeight / 100;
  context.clearRect(0, 0, width, height);
  context.fillStyle = context.strokeStyle = spectrumBrush(width, height);
  context.globalAlpha = opacity;
  if (settings.spectrumMode === 'bars') drawBars(width, height, plotHeight);
  else drawLine(width, height, plotHeight, scale, opacity);
  context.globalAlpha = 1;
  if (falling) invalidate();
}

new ResizeObserver(invalidate).observe(canvas);
if (bridge) {
  bridge.addEventListener('message', ({data}) => {
    if (data?.type === 'theme') {
      hubLight = data.light;
      applyTheme();
      return;
    }
    if (data?.version !== 1) return;
    if (data.type === 'settings') {
      applySettings(data.values);
    } else if (data.type === 'media') {
      track = data;
      cues = parseLrc(data.lyrics ?? '');
      timeline = undefined;
      renderTrack();
      renderLyrics();
    } else if (data.type === 'mediaPosition') {
      timeline = {...data, received: performance.now()};
      renderLyrics();
    } else if (data.type === 'audio' && Array.isArray(data.bands)) {
      if (data.streamId !== streamId) {
        streamId = data.streamId;
        levels.fill(0);
      }
      if (bands.length || data.bands.length) invalidate();
      bands = data.bands;
    }
  });
  bridge.postMessage({type: 'ready', version: 1});
} else {
  track = {title: '挂件示例预览', artist: 'muse'};
  cues = parseLrc('[00:00.00]让光和声音在这里重合\n[00:05.00]下一段旋律正在展开');
  timeline = {position: 0, duration: 0, playing: true, rate: 1, received: performance.now()};
  applySettings({});
  const animate = now => {
    bands = Array.from({length: 64}, (_, i) =>
      Math.pow(0.5 + 0.5 * Math.sin(i * 0.22 - now / 190), 2) * (0.9 - 0.65 * i / 64));
    invalidate();
    requestAnimationFrame(animate);
  };
  requestAnimationFrame(animate);
}
