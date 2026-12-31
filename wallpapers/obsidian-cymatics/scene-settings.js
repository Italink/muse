(() => {
  const schema = [
    {key: 'colorMode', type: 'select', default: 'obsidian', options: ['obsidian', 'white', 'artwork', 'custom']},
    {key: 'paletteStrength', type: 'number', default: 1, min: 0.2, max: 1.6},
    {key: 'primaryColor', type: 'color', default: '#121212'},
    {key: 'secondaryColor', type: 'color', default: '#A3A3A3'},
    {key: 'lightAngle', type: 'number', default: 135, min: 0, max: 360},
    {key: 'lightElevation', type: 'number', default: 26, min: 14, max: 75},
    {key: 'shadowSoftness', type: 'number', default: 1, min: 0.2, max: 2},
    {key: 'aoStrength', type: 'number', default: 1, min: 0, max: 2},
    {key: 'bloomStrength', type: 'number', default: 0.34, min: 0, max: 1.2},
    {key: 'particleShape', type: 'select', default: 'crystal', options: ['crystal', 'cube', 'star', 'stone']},
    {key: 'motionMode', type: 'select', default: 'radial-spectrum', options: ['radial-spectrum', 'wave', 'hybrid']},
    {key: 'radialBands', type: 'select', default: '96', options: ['64', '96', '128']},
    {key: 'ringSeparation', type: 'number', default: 0, min: 0, max: 1.6},
    {key: 'rockCount', type: 'number', default: 108000, min: 12000, max: 180000},
    {key: 'rockScale', type: 'number', default: 1, min: 0.4, max: 2},
    {key: 'bounceStrength', type: 'number', default: 1, min: 0, max: 2},
    {key: 'rockMotion', type: 'number', default: 1, min: 0, max: 2},
    {key: 'spinStrength', type: 'number', default: 1, min: 0, max: 2},
    {key: 'discScale', type: 'number', default: 1, min: 0.7, max: 1.3},
    {key: 'showNowPlaying', type: 'boolean', default: true},
    {key: 'engraveDepth', type: 'number', default: 1, min: 0.3, max: 2},
    {key: 'fontStyle', type: 'select', default: 'geometric', options: ['geometric', 'serif']},
    {key: 'showLyrics', type: 'boolean', default: true},
    {key: 'lyricsOffsetMs', type: 'number', default: 0, min: -2000, max: 2000},
    {key: 'audioSource', type: 'select', default: 'mix', options: ['mix', 'vocals', 'drums', 'bass', 'other', 'accompaniment']},
    {key: 'stemPerformance', type: 'select', default: 'low', options: ['low', 'balanced', 'quality']},
    {key: 'gain', type: 'number', default: 1.15, min: 0.25, max: 3},
    {key: 'angularModulation', type: 'number', default: 0.75, min: 0, max: 1.5},
    {key: 'releaseMs', type: 'number', default: 160, min: 20, max: 800},
    {key: 'frameRate', type: 'select', default: '60', options: ['native', '120', '60', '30']},
    {key: 'renderScale', type: 'number', default: 1, min: 0.5, max: 1.5},
    {key: 'advanced', type: 'boolean', default: false},
    {key: 'idleBreath', type: 'number', default: 0.55, min: 0, max: 1.5},
    {key: 'vignette', type: 'number', default: 0.16, min: 0, max: 0.6},
    {key: 'analysisAdapt', type: 'boolean', default: true},
    {key: 'analysisGainDb', type: 'number', default: 0, min: -24, max: 24},
    {key: 'analysisResponse', type: 'number', default: 1, min: 0, max: 8},
    {key: 'analysisPeakWidth', type: 'number', default: 1.5, min: 0.25, max: 12},
    {key: 'analysisContrast', type: 'number', default: 1.2, min: 0.5, max: 3},
    {key: 'analysisValleyFloor', type: 'number', default: 0.02, min: 0, max: 0.3},
    {key: 'analysisToneWeight', type: 'number', default: 0.85, min: 0, max: 1}
  ];

  const defaults = {};
  for (const item of schema) defaults[item.key] = item.default;

  function clamp(value, min, max) {
    return Math.max(min, Math.min(max, value));
  }

  function sanitize(values, target = {...defaults}) {
    if (!values || typeof values !== 'object') return target;
    for (const item of schema) {
      if (!(item.key in values)) continue;
      const raw = values[item.key];
      if (item.type === 'number') {
        const parsed = typeof raw === 'number' ? raw : Number(raw);
        if (Number.isFinite(parsed)) target[item.key] = clamp(parsed, item.min, item.max);
      } else if (item.type === 'boolean') {
        if (typeof raw === 'boolean') target[item.key] = raw;
        else if (raw === 'true' || raw === '1') target[item.key] = true;
        else if (raw === 'false' || raw === '0') target[item.key] = false;
      } else if (item.type === 'color') {
        if (typeof raw === 'string' && /^#[0-9a-f]{6}$/i.test(raw)) target[item.key] = raw.toUpperCase();
      } else if (item.type === 'select') {
        if (typeof raw === 'string' && item.options.includes(raw)) target[item.key] = raw;
      }
    }
    return target;
  }

  function fromQuery(search) {
    const query = new URLSearchParams(search);
    const values = {};
    for (const item of schema) {
      if (query.has(item.key)) values[item.key] = query.get(item.key);
    }
    return values;
  }

  window.museObsidianSettings = Object.freeze({schema, defaults, sanitize, fromQuery});
})();
