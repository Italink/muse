(() => {
  const ambient = document.querySelector('#ambient');
  const planes = [...ambient.querySelectorAll('.ambient-plane')];
  const stats = window.museSceneStats = {backgroundUpdates: 0, paletteExtractions: 0, spectrumFrames: 0, drawMs: 0, maxDrawMs: 0};
  let options = {...window.museWallpaperDefaults};
  let colors = [], source = 'default', artwork = '', revision = 0, plane = 0, signature = '';
  let opacities = [0, 0], fadeActive = false, fadeElapsed = 0, fadeDuration = 0, fadeFromOpacity = 0, planesDirty = false;
  let pendingArtwork = Promise.resolve();
  const reducedMotion = () => Boolean(window.matchMedia?.('(prefers-reduced-motion: reduce)').matches);
  function syncPlanes() {
    planes[0].style.opacity = opacities[0].toFixed(4);
    planes[1].style.opacity = opacities[1].toFixed(4);
  }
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
    const outgoing = plane;
    plane = 1 - plane;
    planes[plane].style.background = background;
    const durationSec = signature && transition && !reducedMotion()
      ? Math.max(0, Number(options.ambientTransitionMs) || 0) / 1000 : 0;
    if (durationSec <= 0) {
      fadeActive = false;
      opacities[plane] = 1;
      opacities[outgoing] = 0;
    } else {
      fadeActive = true;
      fadeElapsed = 0;
      fadeDuration = durationSec;
      fadeFromOpacity = opacities[outgoing];
      opacities[plane] = 0;
      window.dispatchEvent(new Event('muse:activity'));
    }
    syncPlanes();
    signature = key; stats.backgroundUpdates++;
    window.dispatchEvent(new CustomEvent('muse:palette', {detail: tones}));
  }
  function step(timestamp, delta, warmup = false) {
    if (!fadeActive) {
      if (!warmup && planesDirty) { syncPlanes(); planesDirty = false; }
      return false;
    }
    fadeElapsed += Math.max(0, Number(delta) || 0);
    const t = fadeDuration > 0 ? Math.min(1, fadeElapsed / fadeDuration) : 1;
    const eased = t < 0.5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2;
    opacities[plane] = eased;
    opacities[1 - plane] = fadeFromOpacity * (1 - eased);
    if (t >= 1) {
      fadeActive = false;
      opacities[plane] = 1;
      opacities[1 - plane] = 0;
    }
    if (warmup) planesDirty = true;
    else { syncPlanes(); planesDirty = false; }
    return fadeActive;
  }
  function setArtwork(value) {
    const valid = /^data:image\/(png|jpeg);base64,/.test(value || '') ? value : '';
    if (artwork === valid) return;
    artwork = valid; const current = ++revision;
    if (!valid) { colors = []; pendingArtwork = Promise.resolve(); paint(true); return; }
    const image = new Image();
    pendingArtwork = new Promise(resolve => {
      image.onload = () => {
        if (current === revision) {
          try { colors = palette(image); stats.paletteExtractions++; } catch { colors = []; }
          paint(true);
        }
        resolve();
      };
      image.onerror = () => {
        if (current === revision) { colors = []; paint(true); }
        resolve();
      };
      image.src = valid;
    });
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
  window.museAmbient = {configure(values) {options = {...options,...values}; paint();}, setArtwork, step,
    whenReady: () => pendingArtwork,
    get source() {return source;}, get colors() {return colors;}, get transitioning() {return fadeActive;}};
  paint();
})();
