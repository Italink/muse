(() => {
  const ambient = document.querySelector('#ambient');
  const planes = [...ambient.querySelectorAll('.ambient-plane')];
  const stats = window.museSceneStats = {backgroundUpdates: 0, paletteExtractions: 0, spectrumFrames: 0, drawMs: 0, maxDrawMs: 0};
  let options = {...window.museWallpaperDefaults};
  let colors = [], source = 'default', artwork = '', revision = 0, plane = 0, signature = '';
  function hsl(r, g, b) {
    r /= 255; g /= 255; b /= 255;
    const max = Math.max(r, g, b), min = Math.min(r, g, b), delta = max - min;
    const light = (max + min) / 2;
    const saturation = delta ? delta / (1 - Math.abs(2 * light - 1)) : 0;
    const hue = !delta ? 3.5 : max === r ? ((g - b) / delta) % 6 : max === g ? (b - r) / delta + 2 : (r - g) / delta + 4;
    return [(hue * 60 + 360) % 360, saturation];
  }
  function palette(image) {
    const canvas = document.createElement('canvas'); canvas.width = canvas.height = 32;
    const context = canvas.getContext('2d', {willReadFrequently: true});
    context.drawImage(image, 0, 0, 32, 32);
    const pixels = context.getImageData(0, 0, 32, 32).data, buckets = new Map();
    for (let i = 0; i < pixels.length; i += 4) {
      if (pixels[i + 3] < 128) continue;
      const [h, s] = hsl(pixels[i], pixels[i + 1], pixels[i + 2]);
      const l = (Math.max(pixels[i], pixels[i + 1], pixels[i + 2]) + Math.min(pixels[i], pixels[i + 1], pixels[i + 2])) / 510;
      if (l < .04 || l > .94) continue;
      const key = Math.floor(h / 20), entry = buckets.get(key) || {weight: 0, hue: h, saturation: s};
      entry.weight += .1 + s * (1 - Math.abs(l - .45)); buckets.set(key, entry);
    }
    const ranked = [...buckets.values()].sort((a, b) => b.weight - a.weight);
    const first = ranked[0] || {hue: 210, saturation: .4};
    const second = ranked.find(v => Math.min(Math.abs(v.hue - first.hue), 360 - Math.abs(v.hue - first.hue)) > 35) || {...first, hue: (first.hue + 42) % 360};
    return [first, second];
  }
  function paint(transition = false) {
    const derived = options.ambientPalette === 'artwork' && colors.length;
    source = derived ? 'artwork' : options.ambientPalette === 'manual' ? 'manual' : 'default';
    const tones = derived ? colors.map(v => `hsl(${v.hue} ${Math.max(.18, Math.min(.8, v.saturation)) * options.ambientSaturation}% 47%)`) : [options.ambientColor, options.ambientSecondaryColor];
    const key = JSON.stringify([tones, ...['backgroundColor','ambientIntensity','ambientSpread','ambientX','ambientY','ambientTexture','ambientVignette','ambientBrightness','ambientTransitionMs'].map(k => options[k])]);
    if (key === signature) return;
    const x = options.ambientX, y = options.ambientY, spread = options.ambientSpread, strength = options.ambientIntensity / 100;
    const background = [
      `radial-gradient(ellipse ${spread * 1.2}% ${spread}% at ${x}% ${y}%, color-mix(in srgb, ${tones[0]} ${strength * 58}%, transparent), transparent 90%)`,
      `radial-gradient(ellipse ${spread}% ${spread * .8}% at ${Math.min(100,x + 23)}% ${Math.max(0,y - 19)}%, color-mix(in srgb, ${tones[1]} ${strength * 32}%, transparent), transparent 90%)`,
      'linear-gradient(155deg, #03060965, transparent 48%, #03060a45)', options.backgroundColor,
    ].join(',');
    ambient.style.backgroundColor = options.backgroundColor;
    ambient.style.filter = `brightness(${options.ambientBrightness / 100})`;
    ambient.style.setProperty('--texture-opacity', options.ambientTexture / 100);
    ambient.style.setProperty('--vignette-opacity', options.ambientVignette / 100);
    ambient.style.setProperty('--ambient-transition', options.ambientTransitionMs + 'ms');
    plane = 1 - plane;
    planes[plane].style.background = background;
    planes[plane].style.transitionDuration = signature && transition ? '' : '0ms';
    planes[plane].classList.add('active'); planes[1 - plane].classList.remove('active');
    signature = key; stats.backgroundUpdates++;
    window.dispatchEvent(new CustomEvent('muse:palette', {detail: tones}));
  }
  function setArtwork(value) {
    const valid = /^data:image\/(png|jpeg);base64,/.test(value || '') ? value : '';
    if (artwork === valid) return;
    artwork = valid; const current = ++revision;
    if (!valid) { colors = []; paint(true); return; }
    const image = new Image();
    image.onload = () => {
      if (current !== revision) return;
      try { colors = palette(image); stats.paletteExtractions++; } catch { colors = []; }
      paint(true);
    };
    image.onerror = () => { if (current === revision) { colors = []; paint(true); } };
    image.src = valid;
  }
  const grain = document.createElement('canvas'); grain.width = grain.height = 128;
  const noise = grain.getContext('2d'), pixels = noise.createImageData(128,128);
  let seed = 137;
  for (let i = 0; i < pixels.data.length; i += 4) {
    seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
    pixels.data[i] = pixels.data[i + 1] = pixels.data[i + 2] = seed >>> 24; pixels.data[i + 3] = 220;
  }
  noise.putImageData(pixels,0,0);
  ambient.querySelector('.grain').style.backgroundImage = `url(${grain.toDataURL()})`;
  window.museAmbient = {configure(values) {options = {...options,...values}; paint();}, setArtwork,
    get source() {return source;}, get colors() {return colors;}};
  paint();
})();
