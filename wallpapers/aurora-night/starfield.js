(() => {
  'use strict';

  const SRC_W = 3328;
  const SRC_H = 1920;
  const MAX_STARS = 220;
  const BASE_STARS = 116;

  // Conservative clear-sky floor in normalized source coordinates (nx -> max ny)
  // calibrated against poster.webp so stars stay clear of the subject and bright clouds.
  const SKY_HORIZON = [
    [0.00, 0.09],
    [0.10, 0.14],
    [0.19, 0.20],
    [0.28, 0.22],
    [0.36, 0.24],
    [0.43, 0.35],
    [0.52, 0.48],
    [0.62, 0.56],
    [0.74, 0.61],
    [0.84, 0.58],
    [0.92, 0.54],
    [1.00, 0.52]
  ];

  const STAR_PALETTE = [
    [238, 247, 255],
    [214, 236, 255],
    [194, 224, 255],
    [176, 246, 234],
    [218, 202, 255],
    [248, 252, 255]
  ];

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));

  function skyFloorAt(nx) {
    if (nx <= SKY_HORIZON[0][0]) return SKY_HORIZON[0][1];
    for (let i = 1; i < SKY_HORIZON.length; i++) {
      const [x1, y1] = SKY_HORIZON[i];
      if (nx <= x1) {
        const [x0, y0] = SKY_HORIZON[i - 1];
        const t = (nx - x0) / Math.max(1e-5, x1 - x0);
        return y0 + (y1 - y0) * t;
      }
    }
    return SKY_HORIZON[SKY_HORIZON.length - 1][1];
  }

  function skyVisibility(nx, ny) {
    const floor = skyFloorAt(nx);
    if (ny >= floor || ny < 0.012 || nx < 0.008 || nx > 0.992) return 0;
    const edgeFade = clamp((floor - ny) / 0.075, 0, 1);
    let mask = edgeFade * edgeFade * (3 - 2 * edgeFade);

    // Softly dim stars passing behind the brightest aurora curtain core.
    const auroraDx = (nx - 0.51) / 0.19;
    const auroraDy = (ny - 0.17) / 0.24;
    const auroraDist = auroraDx * auroraDx + auroraDy * auroraDy;
    if (auroraDist < 1) {
      mask *= 0.48 + 0.52 * auroraDist;
    }

    // Softly calm stars directly behind the lyric text zone so text stays crisp.
    if (nx > 0.60 && nx < 0.92 && ny > 0.21 && ny < 0.48) {
      const lx = Math.min((nx - 0.60) / 0.06, (0.92 - nx) / 0.06, 1);
      const ly = Math.min((ny - 0.21) / 0.05, (0.48 - ny) / 0.05, 1);
      mask *= 1 - 0.52 * Math.min(lx, ly);
    }

    return mask;
  }

  function createRng(seed) {
    let state = seed >>> 0;
    return () => {
      state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
      return state / 4294967296;
    };
  }

  function buildCatalog() {
    const rand = createRng(20261211);
    const catalog = [];

    // Curated hero anchor stars in deep dark sky pockets to balance composition.
    const anchors = [
      [0.86, 0.11, 2],
      [0.93, 0.21, 2],
      [0.77, 0.14, 2],
      [0.14, 0.06, 2],
      [0.06, 0.05, 1],
      [0.95, 0.37, 2],
      [0.68, 0.20, 1],
      [0.83, 0.49, 1],
      [0.24, 0.11, 2],
      [0.62, 0.46, 1]
    ];

    for (let i = 0; i < anchors.length; i++) {
      const [nx, ny, tier] = anchors[i];
      const mask = skyVisibility(nx, ny);
      if (mask <= 0.15) continue;
      const colorIdx = Math.floor(rand() * STAR_PALETTE.length);
      const color = STAR_PALETTE[colorIdx];
      catalog.push({
        nx,
        ny,
        mask,
        tier,
        radius: tier === 2 ? 1.55 + rand() * 0.55 : 1.05 + rand() * 0.4,
        baseAlpha: (tier === 2 ? 0.52 : 0.36) + rand() * 0.2,
        twinkleSpeed: 0.75 + rand() * 1.45,
        phase: rand() * Math.PI * 2,
        rhythmGroup: i % 4,
        rhythmWeight: 0.55 + rand() * 0.45,
        colorIdx,
        color
      });
    }

    let attempts = 0;
    while (catalog.length < MAX_STARS && attempts < 5000) {
      attempts++;
      const nx = 0.015 + rand() * 0.97;
      const ny = 0.018 + rand() * 0.60;
      const mask = skyVisibility(nx, ny);
      if (mask < 0.12) continue;

      // Keep minimum spacing so stars do not clump unnaturally.
      let tooClose = false;
      const minDistSq = 0.00028;
      for (let i = 0; i < catalog.length; i++) {
        const dx = catalog[i].nx - nx;
        const dy = (catalog[i].ny - ny) * 0.62;
        if (dx * dx + dy * dy < minDistSq) {
          tooClose = true;
          break;
        }
      }
      if (tooClose) continue;

      const roll = rand();
      const tier = roll > 0.91 && mask > 0.58 ? 2 : roll > 0.64 ? 1 : 0;
      const radius =
        tier === 2
          ? 1.35 + rand() * 0.55
          : tier === 1
            ? 0.95 + rand() * 0.48
            : 0.52 + rand() * 0.45;
      const baseAlpha =
        tier === 2
          ? 0.56 + rand() * 0.24
          : tier === 1
            ? 0.40 + rand() * 0.24
            : 0.25 + rand() * 0.26;

      const colorIdx = Math.floor(rand() * STAR_PALETTE.length);
      catalog.push({
        nx,
        ny,
        mask,
        tier,
        radius,
        baseAlpha,
        twinkleSpeed: 0.65 + rand() * 1.75,
        phase: rand() * Math.PI * 2,
        rhythmGroup: Math.floor(rand() * 4),
        rhythmWeight: 0.35 + rand() * 0.65,
        colorIdx,
        color: STAR_PALETTE[colorIdx]
      });
    }

    return catalog;
  }

  function createStarfield(canvas) {
    const ctx = canvas.getContext('2d');
    const catalog = buildCatalog();
    let dpr = 1;
    let width = 1;
    let height = 1;
    let cover = {offsetX: 0, offsetY: 0, drawW: 1, drawH: 1};

    let rhythmPulse = 0;
    let accentGlow = 0;
    let smoothEnergy = 0;
    let framesDrawn = 0;
    let activeCount = 0;

    function resize(maxDpr) {
      dpr = Math.min(window.devicePixelRatio || 1, maxDpr);
      const vw = Math.max(1, window.innerWidth);
      const vh = Math.max(1, window.innerHeight);
      width = Math.max(1, Math.round(vw * dpr));
      height = Math.max(1, Math.round(vh * dpr));
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
      }
      const scale = Math.max(width / SRC_W, height / SRC_H);
      const drawW = SRC_W * scale;
      const drawH = SRC_H * scale;
      cover = {
        offsetX: (width - drawW) * 0.5,
        offsetY: (height - drawH) * 0.5,
        drawW,
        drawH
      };
    }

    function clear() {
      ctx.clearRect(0, 0, width, height);
      activeCount = 0;
    }

    function updateRhythm(dtMs, signal) {
      const beat = clamp(Number(signal.beatPulse) || 0, 0, 1);
      const onset = clamp(Number(signal.onsetPulse) || 0, 0, 1);
      const energy = clamp(Number(signal.energy) || 0, 0, 1);

      const energyRate = energy > smoothEnergy ? 1 - Math.exp(-dtMs / 90) : 1 - Math.exp(-dtMs / 360);
      smoothEnergy += (energy - smoothEnergy) * energyRate;

      const deltaEnergy = Math.max(0, energy - smoothEnergy) * 2.4;
      const impulse = clamp(Math.max(beat, onset * 0.92, deltaEnergy), 0, 1);

      const decay = Math.exp(-dtMs / 360);
      rhythmPulse = Math.max(impulse, rhythmPulse * decay);
      const accentDecay = Math.exp(-dtMs / 240);
      accentGlow = Math.max(Math.max(onset, beat * 0.85), accentGlow * accentDecay);
    }

    const SPRITE_CELL = 64;
    const SPRITE_BASE_R = 4.0;
    const spriteAtlas = document.createElement('canvas');
    spriteAtlas.width = STAR_PALETTE.length * SPRITE_CELL;
    spriteAtlas.height = 3 * SPRITE_CELL;
    const spriteCtx = spriteAtlas.getContext('2d');
    for (let c = 0; c < STAR_PALETTE.length; c++) {
      const [r, g, b] = STAR_PALETTE[c];
      for (let tier = 0; tier < 3; tier++) {
        const cx = c * SPRITE_CELL + SPRITE_CELL * 0.5;
        const cy = tier * SPRITE_CELL + SPRITE_CELL * 0.5;
        if (tier >= 1) {
          const haloR = SPRITE_BASE_R * (tier === 2 ? 4.4 : 3.2);
          const grad = spriteCtx.createRadialGradient(cx, cy, 0, cx, cy, haloR);
          grad.addColorStop(0, `rgba(${r},${g},${b},0.55)`);
          grad.addColorStop(0.42, `rgba(${r},${g},${b},0.18)`);
          grad.addColorStop(1, `rgba(${r},${g},${b},0)`);
          spriteCtx.fillStyle = grad;
          spriteCtx.beginPath();
          spriteCtx.arc(cx, cy, haloR, 0, Math.PI * 2);
          spriteCtx.fill();
        }
        if (tier === 2) {
          const arm = SPRITE_BASE_R * 4.8;
          const thin = SPRITE_BASE_R * 0.34;
          const hGrad = spriteCtx.createLinearGradient(cx - arm, cy, cx + arm, cy);
          hGrad.addColorStop(0, `rgba(${r},${g},${b},0)`);
          hGrad.addColorStop(0.5, 'rgba(250,253,255,0.88)');
          hGrad.addColorStop(1, `rgba(${r},${g},${b},0)`);
          spriteCtx.fillStyle = hGrad;
          spriteCtx.fillRect(cx - arm, cy - thin * 0.5, arm * 2, thin);

          const vGrad = spriteCtx.createLinearGradient(cx, cy - arm, cx, cy + arm);
          vGrad.addColorStop(0, `rgba(${r},${g},${b},0)`);
          vGrad.addColorStop(0.5, 'rgba(250,253,255,0.88)');
          vGrad.addColorStop(1, `rgba(${r},${g},${b},0)`);
          spriteCtx.fillStyle = vGrad;
          spriteCtx.fillRect(cx - thin * 0.5, cy - arm, thin, arm * 2);
        }
        spriteCtx.fillStyle = 'rgba(252,254,255,1)';
        spriteCtx.beginPath();
        spriteCtx.arc(cx, cy, SPRITE_BASE_R * 0.72, 0, Math.PI * 2);
        spriteCtx.fill();
      }
    }

    function drawStar(star, x, y, alpha, scaleBoost, spikeBoost) {
      const rad = star.radius * dpr * scaleBoost;
      const tier = star.tier >= 1 ? star.tier : (scaleBoost > 1.12 ? 1 : 0);
      const spikeScale = tier === 2 ? (1 + spikeBoost * 0.25) : 1;
      const drawSize = (rad / SPRITE_BASE_R) * SPRITE_CELL * spikeScale;
      ctx.globalAlpha = clamp(alpha, 0, 1);
      ctx.drawImage(spriteAtlas, star.colorIdx * SPRITE_CELL, tier * SPRITE_CELL, SPRITE_CELL, SPRITE_CELL,
        x - drawSize * 0.5, y - drawSize * 0.5, drawSize, drawSize);
    }

    function draw(nowMs, dtMs, settings, signal, warmup = false) {
      if (!settings.showStars) {
        if (!warmup && activeCount > 0) clear();
        return;
      }

      updateRhythm(dtMs, signal);
      if (warmup) return;
      ctx.clearRect(0, 0, width, height);

      const count = clamp(Math.round(BASE_STARS * settings.starDensity), 18, catalog.length);
      const rhythmStrength = clamp(settings.starRhythm, 0, 1.5);
      const t = nowMs / 1000;
      const brightness = clamp(settings.videoBrightness, 0.4, 1.4);
      const ambientScale = 0.65 + 0.35 * brightness;

      let drawn = 0;
      const prevAlpha = ctx.globalAlpha;
      for (let i = 0; i < count; i++) {
        const star = catalog[i];
        const x = cover.offsetX + star.nx * cover.drawW;
        const y = cover.offsetY + star.ny * cover.drawH;
        if (x < -16 || x > width + 16 || y < -16 || y > height + 16) continue;

        const naturalTwinkle = 0.68 + 0.32 * Math.sin(t * star.twinkleSpeed + star.phase);
        const wave = 0.5 + 0.5 * Math.cos(t * 1.6 - star.rhythmGroup * (Math.PI * 0.5));
        const groupMatch = 0.25 + 0.75 * Math.pow(wave, 1.2);
        const shimmer = (rhythmPulse * groupMatch * 0.92 + smoothEnergy * 0.32) * star.rhythmWeight * rhythmStrength;
        const spikeLift = (accentGlow * groupMatch * 1.05 + smoothEnergy * 0.28) * star.rhythmWeight * rhythmStrength;

        const alpha = clamp(
          (star.baseAlpha * naturalTwinkle + shimmer * (star.tier === 2 ? 0.58 : 0.48)) * star.mask * ambientScale,
          0,
          0.99
        );
        if (alpha < 0.025) continue;

        const scaleBoost = 1 + shimmer * (star.tier === 2 ? 0.38 : 0.28);
        drawStar(star, x, y, alpha, scaleBoost, spikeLift);
        drawn++;
      }

      ctx.globalAlpha = prevAlpha;
      activeCount = drawn;
      framesDrawn++;
    }

    function state() {
      return {
        activeCount,
        framesDrawn,
        rhythmPulse: Number(rhythmPulse.toFixed(3)),
        smoothEnergy: Number(smoothEnergy.toFixed(3))
      };
    }

    return Object.freeze({resize, clear, draw, state});
  }

  window.museAuroraStarfield = Object.freeze({createStarfield});
})();
