(() => {
  'use strict';

  const schema = [
    {key: 'videoMotion', type: 'boolean', default: true},
    {key: 'videoSpeed', type: 'number', default: 1, min: 0.5, max: 2},
    {key: 'awakeningMode', type: 'select', default: 'hybrid', options: ['hybrid', 'periodic', 'idle-only']},
    {key: 'awakeningIntervalSec', type: 'number', default: 28, min: 12, max: 120},
    {key: 'awakeningAudioTrigger', type: 'boolean', default: true},
    {key: 'videoBrightness', type: 'number', default: 1, min: 0.5, max: 1.35},
    {key: 'showAtmosphere', type: 'boolean', default: true},
    {key: 'atmosphereDensity', type: 'number', default: 1, min: 0.3, max: 2.5},
    {key: 'showSpectrum', type: 'boolean', default: true},
    {key: 'spectrumStyle', type: 'select', default: 'mist-veil', options: ['mist-veil', 'silver-filament', 'obsidian-blade', 'hairline']},
    {key: 'barCount', type: 'number', default: 256, min: 40, max: 256},
    {key: 'spectrumMirror', type: 'boolean', default: true},
    {key: 'spectrumParticles', type: 'boolean', default: true},
    {key: 'spectrumPalette', type: 'select', default: 'crimson-silver', options: ['crimson-silver', 'silver', 'crimson', 'custom']},
    {key: 'accentColor', type: 'color', default: '#A81E28'},
    {key: 'gain', type: 'number', default: 2.5, min: 0.25, max: 3},
    {key: 'glowStrength', type: 'number', default: 0.75, min: 0, max: 1.5},
    {key: 'releaseMs', type: 'number', default: 20, min: 0, max: 800},
    {key: 'showLyrics', type: 'boolean', default: true},
    {key: 'lyricDissolve', type: 'boolean', default: true},
    {key: 'lyricFont', type: 'font', default: ''},
    {key: 'lyricScale', type: 'number', default: 1, min: 0.75, max: 1.4},
    {key: 'lyricsOffsetMs', type: 'number', default: 0, min: -2000, max: 2000},
    {key: 'showNowPlaying', type: 'boolean', default: true},
    {key: 'showIdleClock', type: 'boolean', default: true},
    {key: 'clockFont', type: 'font', default: ''},
    {key: 'audioSource', type: 'select', default: 'mix', options: ['mix', 'vocals', 'drums', 'bass', 'other', 'accompaniment']},
    {key: 'stemPerformance', type: 'select', default: 'low', options: ['low', 'balanced', 'quality']},
    {key: 'frameRate', type: 'select', default: 'native', options: ['native', '120', '60', '30']},
    {key: 'advanced', type: 'boolean', default: false},
    {key: 'vignette', type: 'number', default: 0.18, min: 0, max: 0.75},
    {key: 'analysisAdapt', type: 'boolean', default: true},
    {key: 'analysisGainDb', type: 'number', default: 0, min: -24, max: 24},
    {key: 'analysisResponse', type: 'number', default: 1, min: 0, max: 8},
    {key: 'analysisPeakWidth', type: 'number', default: 1.5, min: 0.25, max: 12},
    {key: 'analysisContrast', type: 'number', default: 1.2, min: 0.5, max: 3},
    {key: 'analysisValleyFloor', type: 'number', default: 0.02, min: 0, max: 0.3},
    {key: 'analysisToneWeight', type: 'number', default: 0.85, min: 0, max: 1}
  ];

  const defaults = Object.freeze(Object.fromEntries(schema.map(item => [item.key, item.default])));
  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));

  function merge(target, values) {
    if (!values || typeof values !== 'object') return target;
    for (const item of schema) {
      if (!(item.key in values)) continue;
      const value = values[item.key];
      if (item.type === 'number' && Number.isFinite(value)) {
        target[item.key] = clamp(value, item.min, item.max);
      } else if (item.type === 'boolean' && typeof value === 'boolean') {
        target[item.key] = value;
      } else if (item.type === 'color' && typeof value === 'string' && /^#[a-f0-9]{6}$/i.test(value)) {
        target[item.key] = value;
      } else if (item.type === 'select' && typeof value === 'string' && item.options.includes(value)) {
        target[item.key] = value;
      } else if (item.type === 'font' && typeof value === 'string') {
        const cleanFont = value.replace(/[\u0000-\u001f;{}<>]/g, '').trim().slice(0, 160);
        target[item.key] = cleanFont;
      }
    }
    return target;
  }

  function fromQuery(search) {
    const query = new URLSearchParams(search);
    const out = {};
    for (const item of schema) {
      if (!query.has(item.key)) continue;
      const raw = query.get(item.key);
      if (item.type === 'number') {
        const parsed = Number(raw);
        if (Number.isFinite(parsed)) out[item.key] = parsed;
      } else if (item.type === 'boolean') {
        out[item.key] = raw === 'true' || raw === '1';
      } else {
        out[item.key] = raw;
      }
    }
    return out;
  }

  window.museItachiSettings = Object.freeze({schema, defaults, merge, fromQuery});
})();
