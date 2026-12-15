(() => {
  'use strict';

  const schema = [
    {key: 'videoMotion', type: 'boolean', default: true},
    {key: 'videoSpeed', type: 'number', default: 2.5, min: 0.25, max: 4},
    {key: 'videoBrightness', type: 'number', default: 1, min: 0.4, max: 1.4},
    {key: 'showStars', type: 'boolean', default: true},
    {key: 'starDensity', type: 'number', default: 8, min: 0.3, max: 8},
    {key: 'starRhythm', type: 'number', default: 1.5, min: 0, max: 1.5},
    {key: 'showSpectrum', type: 'boolean', default: true},
    {key: 'spectrumStyle', type: 'select', default: 'cloud-ice', options: ['bars', 'cloud-ice', 'native-aurora', 'ribbon', 'constellation']},
    {key: 'auroraDepth', type: 'number', default: 1, min: 0.25, max: 1.5},
    {key: 'barCount', type: 'number', default: 256, min: 40, max: 256},
    {key: 'constellationSegments', type: 'number', default: 24, min: 16, max: 64},
    {key: 'spectrumColorMode', type: 'select', default: 'aurora', options: ['aurora', 'silver', 'custom']},
    {key: 'accentColor', type: 'color', default: '#7CF3D6'},
    {key: 'spectrumMirror', type: 'boolean', default: true},
    {key: 'gain', type: 'number', default: 2.5, min: 0.25, max: 3},
    {key: 'glowStrength', type: 'number', default: 0.75, min: 0, max: 1.5},
    {key: 'showLyrics', type: 'boolean', default: true},
    {key: 'lyricDissolve', type: 'boolean', default: true},
    {key: 'lyricScale', type: 'number', default: 1, min: 0.75, max: 1.4},
    {key: 'lyricsOffsetMs', type: 'number', default: 0, min: -2000, max: 2000},
    {key: 'showNowPlaying', type: 'boolean', default: true},
    {key: 'fontStyle', type: 'select', default: 'thin-sans', options: ['thin-sans', 'thin-serif']},
    {key: 'audioSource', type: 'select', default: 'mix', options: ['mix', 'vocals', 'drums', 'bass', 'other', 'accompaniment']},
    {key: 'stemPerformance', type: 'select', default: 'low', options: ['low', 'balanced', 'quality']},
    {key: 'frameRate', type: 'select', default: 'native', options: ['native', '120', '60', '30']},
    {key: 'advanced', type: 'boolean', default: false},
    {key: 'releaseMs', type: 'number', default: 20, min: 0, max: 800},
    {key: 'vignette', type: 'number', default: 0.22, min: 0, max: 0.8},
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

  window.museAuroraSettings = Object.freeze({schema, defaults, merge, fromQuery});
})();
