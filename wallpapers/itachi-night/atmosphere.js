(() => {
  'use strict';

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

  function mulberry32(seed) {
    let a = seed >>> 0;
    return () => {
      a |= 0;
      a = (a + 0x6D2B79F5) | 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  function createAtmosphere(canvas) {
    const ctx = canvas.getContext('2d');
    const rand = mulberry32(20261213);
    const MAX_PARTICLES = 96;
    const particles = [];

    for (let i = 0; i < MAX_PARTICLES; i++) {
      particles.push({
        nx: rand() * 0.42,
        ny: rand(),
        vx: -(0.004 + rand() * 0.011),
        vy: -0.002 + (rand() - 0.5) * 0.006,
        size: 0.7 + rand() * 1.45,
        phase: rand() * Math.PI * 2,
        freq: 0.4 + rand() * 0.9,
        alpha: 0.08 + rand() * 0.24,
        crimson: rand() < 0.28
      });
    }

    let dpr = 1;
    let width = 1;
    let height = 1;

    function resize(maxDpr) {
      dpr = Math.min(window.devicePixelRatio || 1, maxDpr || 1.5);
      width = Math.max(1, Math.round(window.innerWidth * dpr));
      height = Math.max(1, Math.round(window.innerHeight * dpr));
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
      }
    }

    function clear() {
      ctx.clearRect(0, 0, width, height);
    }

    function draw(timeSec, settings, audio, awakeningFactor, warmup) {
      if (warmup) return;
      ctx.clearRect(0, 0, width, height);
      if (!settings.showAtmosphere) return;

      const count = Math.min(MAX_PARTICLES, Math.max(8, Math.round(36 * clamp(settings.atmosphereDensity, 0.3, 2.5))));
      const energy = clamp(audio?.energy || 0, 0, 1);
      const awaken = clamp(awakeningFactor || 0, 0, 1);
      const windSpeed = 1 + energy * 0.45 + awaken * 0.25;

      for (let i = 0; i < count; i++) {
        const p = particles[i];
        const t = timeSec * windSpeed;
        const xNorm = (((p.nx + p.vx * t) % 0.44) + 0.44) % 0.44;
        const yNorm = (((p.ny + p.vy * t + Math.sin(t * p.freq + p.phase) * 0.008) % 1) + 1) % 1;
        // Fade cleanly before reaching Itachi's backlit hair silhouette
        const edgeFade = clamp((0.40 - xNorm) / 0.14, 0, 1) * clamp(xNorm / 0.04, 0, 1);
        if (edgeFade <= 0.01) continue;

        const pulse = 0.58 + 0.42 * Math.sin(timeSec * p.freq * 1.4 + p.phase);
        const a = p.alpha * edgeFade * pulse * (0.8 + energy * 0.45 + awaken * 0.35);
        if (a <= 0.008) continue;

        const x = xNorm * width;
        const y = yNorm * height;
        const r = p.size * dpr * (0.9 + energy * 0.25);

        const useCrimson = p.crimson && (awaken > 0.05 || energy > 0.25);
        const mixR = useCrimson ? Math.round(188 + (205 - 188) * awaken) : 208;
        const mixG = useCrimson ? Math.round(196 * (1 - awaken * 0.82)) : 220;
        const mixB = useCrimson ? Math.round(212 * (1 - awaken * 0.80)) : 236;

        ctx.fillStyle = `rgba(${mixR},${mixG},${mixB},${clamp(a, 0, 0.55).toFixed(4)})`;
        ctx.beginPath();
        ctx.arc(x, y, r, 0, Math.PI * 2);
        ctx.fill();
      }
    }

    function state() {
      return {width, height, count: MAX_PARTICLES};
    }

    return Object.freeze({resize, clear, draw, state});
  }

  window.museItachiAtmosphere = Object.freeze({createAtmosphere});
})();
