(() => {
  'use strict';

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
  const mixRgb = (a, b, t) => [
    Math.round(a[0] + (b[0] - a[0]) * t),
    Math.round(a[1] + (b[1] - a[1]) * t),
    Math.round(a[2] + (b[2] - a[2]) * t)
  ];
  const rgba = (rgb, a) => `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(a, 0, 1).toFixed(4)})`;
  const hexToRgb = hex => {
    const clean = String(hex || '#7CF3D6').replace('#', '');
    const n = parseInt(clean, 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  };

  function hash(n) {
    const s = Math.sin(n * 127.1 + 311.7) * 43758.5453123;
    return s - Math.floor(s);
  }

  function resolveStylePalette(style, paletteMode, customHex) {
    const p = paletteMode === 'preset'
      ? (style === 'ink-mist' || style === 'silver-filament' ? 'crimson-ink'
        : style === 'iridescent-veil' || style === 'prism-caustics' ? 'sunlit' : 'aurora')
      : paletteMode;
    if (p === 'custom') {
      const c = hexToRgb(customHex);
      return {
        sample: u => mixRgb(mixRgb(c, [255, 255, 255], 0.42), c, Math.abs(u * 2 - 1)),
        tip: [252, 254, 255],
        line: mixRgb(c, [255, 255, 255], 0.35),
        accent: c
      };
    }
    if (p === 'sunlit') {
      return {
        sample: u => {
          const t = Math.abs(u * 2 - 1);
          if (t < 0.5) return mixRgb([255, 232, 152], [255, 188, 172], t * 2);
          return mixRgb([255, 188, 172], [136, 232, 255], (t - 0.5) * 2);
        },
        tip: [255, 252, 236],
        line: [255, 236, 176],
        accent: [255, 214, 118]
      };
    }
    if (p === 'crimson-ink') {
      return {
        sample: u => {
          const t = Math.abs(u * 2 - 1);
          if (t < 0.28) return mixRgb([214, 52, 66], [230, 236, 244], t / 0.28);
          return mixRgb([230, 236, 244], [148, 162, 182], (t - 0.28) / 0.72);
        },
        tip: [255, 242, 244],
        line: [224, 232, 242],
        accent: [198, 42, 56]
      };
    }
    // aurora default
    return {
      sample: u => {
        const t = Math.abs(u * 2 - 1);
        if (t < 0.55) return mixRgb([124, 248, 218], [136, 214, 255], t / 0.55);
        return mixRgb([136, 214, 255], [198, 168, 255], (t - 0.55) / 0.45);
      },
      tip: [248, 254, 255],
      line: [176, 242, 255],
      accent: [124, 243, 214]
    };
  }

  class ArtisticRenderer {
    constructor() {
      this.canvas = document.createElement('canvas');
      this.ctx = this.canvas.getContext('2d', {alpha: true});
      this.peaks = new Float64Array(256);
      this.prevLevels = new Float64Array(256);
      this.transients = new Float64Array(256);
      this.smooths = new Float64Array(256);
      this.constellationNodes = [];
      this.constellationActive = [];
      this.constellationAlpha = [];
      this.constellationCount = 0;
      this.embers = Array.from({length: 28}, (_, i) => ({
        x: hash(i * 3.1 + 1),
        y: hash(i * 7.3 + 2),
        vy: 0.14 + hash(i * 11.7 + 3) * 0.22,
        vx: (hash(i * 5.9 + 4) - 0.5) * 0.08,
        r: 0.9 + hash(i * 9.1 + 5) * 1.9,
        phase: hash(i * 13.3 + 6) * Math.PI * 2
      }));
      this.halos = [];
      this.haloCooldown = 0;
      this.haloSeed = 0;
      this.prevEnergy = 0;
      this.presence = 0;
    }

    reset() {
      this.peaks.fill(0);
      this.prevLevels.fill(0);
      this.transients.fill(0);
      this.smooths.fill(0);
      this.halos.length = 0;
      this.haloCooldown = 0;
      this.prevEnergy = 0;
      this.constellationCount = 0;
    }

    ensureSize(pxW, pxH) {
      const w = Math.max(1, Math.round(pxW));
      const h = Math.max(1, Math.round(pxH));
      if (this.canvas.width !== w || this.canvas.height !== h) {
        this.canvas.width = w;
        this.canvas.height = h;
      }
    }

    ensureConstellation(segCount) {
      const n = clamp(Math.round(segCount || 28), 16, 64);
      if (this.constellationCount === n) return;
      this.constellationCount = n;
      this.constellationNodes = Array.from({length: n}, (_, i) => {
        const u = n > 1 ? i / (n - 1) : 0.5;
        return {
          u,
          yOff: 0.22 + hash(i * 19.7 + 3.1) * 0.56,
          xJit: (hash(i * 31.3 + 7.7) - 0.5) * (0.45 / n),
          seed: i * 1.618
        };
      });
      this.constellationActive = new Uint8Array(n);
      this.constellationAlpha = new Float32Array(n);
    }

    stepState(dtSec, levels, beatPulse, onsetPulse, settings, active) {
      const n = levels.length;
      if (this.peaks.length !== n) {
        this.peaks = new Float64Array(n);
        this.prevLevels = new Float64Array(n);
        this.transients = new Float64Array(n);
        this.smooths = new Float64Array(n);
      }
      const peakGravity = dtSec * (settings.visualStyle === 'ink-mist' ? 0.62 : 1.35);
      const transDecay = Math.exp(-dtSec * 7.5);
      const smoothAlpha = Math.min(1, dtSec * 6.5);
      let maxVal = 0;
      let energySum = 0;
      for (let i = 0; i < n; i++) {
        const v = active && settings.showSpectrum ? levels[i] : 0;
        if (v > maxVal) maxVal = v;
        energySum += v;
        if (v >= this.peaks[i]) this.peaks[i] = v;
        else this.peaks[i] = Math.max(v, this.peaks[i] - peakGravity);
        const riseVal = Math.max(0, v - this.prevLevels[i]) * 3.8;
        this.transients[i] = clamp(Math.max(this.transients[i] * transDecay, riseVal), 0, 1);
        this.smooths[i] += (v - this.smooths[i]) * smoothAlpha;
        this.prevLevels[i] = v;
      }
      const avgEnergy = n > 0 ? clamp((energySum / n) * 1.85, 0, 1) : 0;
      const rise = avgEnergy - this.prevEnergy;
      this.prevEnergy = avgEnergy;

      if (settings.showSpectrum && (maxVal > 0.004 || avgEnergy > 0.004)) {
        this.presence = Math.min(1, this.presence + dtSec / 0.22);
      } else {
        this.presence = Math.max(0, this.presence - dtSec / 0.55);
      }

      this.haloCooldown = Math.max(0, this.haloCooldown - dtSec);
      if (settings.showSpectrum && settings.solarHalo && active && avgEnergy > 0.10) {
        if (this.haloCooldown <= 0 && (beatPulse > 0.30 || onsetPulse > 0.36 || rise > 0.06)) {
          this.haloCooldown = 0.55;
          if (this.halos.length >= 4) this.halos.shift();
          this.haloSeed = (this.haloSeed + 1) % 97;
          this.halos.push({
            age: 0,
            life: 1.4,
            strength: clamp(0.48 + beatPulse * 0.36 + avgEnergy * 0.26, 0.38, 0.96),
            seed: this.haloSeed * 0.137
          });
        }
      }
      for (let i = this.halos.length - 1; i >= 0; i--) {
        this.halos[i].age += dtSec;
        if (this.halos[i].age >= this.halos[i].life) this.halos.splice(i, 1);
      }

      if (settings.visualStyle === 'constellation') {
        this.ensureConstellation(settings.constellationSegments);
        const seg = this.constellationCount;
        for (let i = 0; i < seg; i++) {
          const lo = Math.floor((i * n) / seg);
          const hi = Math.max(lo + 1, Math.floor(((i + 1) * n) / seg));
          let e = 0;
          for (let j = lo; j < hi; j++) if (levels[j] > e) e = levels[j];
          const wasActive = this.constellationActive[i] === 1;
          if (!wasActive && e > 0.12) {
            this.constellationActive[i] = 1;
            const node = this.constellationNodes[i];
            node.seed += 1.73;
            node.yOff = 0.18 + hash(node.seed * 17.3 + i * 3.1) * 0.58;
            node.xJit = (hash(node.seed * 29.1 + i * 5.7) - 0.5) * (0.55 / seg);
          } else if (wasActive && e < 0.035 && this.constellationAlpha[i] < 0.05) {
            this.constellationActive[i] = 0;
          }
          const target = this.constellationActive[i] ? clamp(e * 1.25 + beatPulse * 0.25, 0, 1) : 0;
          const rate = target > this.constellationAlpha[i] ? 16 : 4.2;
          this.constellationAlpha[i] += (target - this.constellationAlpha[i]) * Math.min(1, dtSec * rate);
        }
      }

      if (settings.artParticles && (settings.visualStyle === 'ink-mist' || settings.visualStyle === 'silver-filament')) {
        for (const em of this.embers) {
          em.y -= em.vy * dtSec * (0.55 + avgEnergy * 1.8 + beatPulse * 0.8);
          em.x += em.vx * dtSec;
          if (em.y < -0.05) {
            em.y = 1.05;
            em.x = hash(em.phase * 13.7 + avgEnergy * 9.3 + this.prevEnergy * 5.1);
          }
          if (em.x < 0) em.x += 1;
          if (em.x > 1) em.x -= 1;
        }
      }

      return {
        avgEnergy,
        maxVal,
        presence: this.presence,
        stillMoving: this.presence > 0.003 || maxVal > 0.002 || this.halos.length > 0
      };
    }

    drawPeakStar(ctx, x, y, arm, coreR, rgb, alpha) {
      const grad = ctx.createRadialGradient(x, y, 0, x, y, arm);
      grad.addColorStop(0, rgba(rgb, alpha * 0.45));
      grad.addColorStop(1, rgba(rgb, 0));
      ctx.fillStyle = grad;
      ctx.beginPath();
      ctx.arc(x, y, arm, 0, Math.PI * 2);
      ctx.fill();

      const thin = Math.max(0.7, coreR * 0.65);
      ctx.fillStyle = rgba([252, 254, 255], alpha * 0.92);
      ctx.fillRect(x - arm, y - thin * 0.5, arm * 2, thin);
      ctx.fillRect(x - thin * 0.5, y - arm, thin, arm * 2);
      ctx.beginPath();
      ctx.arc(x, y, coreR, 0, Math.PI * 2);
      ctx.fill();
    }

    drawHorizonLine(ctx, x, y, span, pal, alpha, dpr) {
      if (alpha <= 0.005) return;
      const grad = ctx.createLinearGradient(x, y, x + span, y);
      grad.addColorStop(0, rgba(pal.line, 0));
      grad.addColorStop(0.16, rgba(pal.line, alpha * 0.48));
      grad.addColorStop(0.5, rgba([245, 250, 255], alpha * 0.82));
      grad.addColorStop(0.84, rgba(pal.line, alpha * 0.48));
      grad.addColorStop(1, rgba(pal.line, 0));
      ctx.fillStyle = grad;
      ctx.fillRect(x, y - 0.5 * dpr, span, Math.max(1, 1.15 * dpr));
    }

    render2D(g, levels, settings, timeSec, beatPulse, dpr) {
      const pxW = Math.max(1, Math.round(g.width * dpr));
      const pxH = Math.max(1, Math.round(g.height * dpr));
      this.ensureSize(pxW, pxH);
      const ctx = this.ctx;
      ctx.setTransform(1, 0, 0, 1, 0, 0);
      ctx.clearRect(0, 0, pxW, pxH);
      if (!settings.showSpectrum || this.presence <= 0.003) return false;

      const pal = resolveStylePalette(settings.visualStyle, settings.stylePalette, settings.styleAccentColor);
      const bx = g.boxX * dpr;
      const by = g.boxY * dpr;
      const bw = Math.max(2, g.boxW * dpr);
      const bh = Math.max(2, g.boxH * dpr);
      const baseY = by + bh * 0.88;
      const maxH = Math.max(4, bh * 0.78);
      const n = levels.length;
      const alpha = this.presence;

      if (settings.visualStyle === 'aurora-bars') {
        this.drawHorizonLine(ctx, bx, baseY, bw, pal, alpha * 0.45, dpr);
        const step = bw / Math.max(1, n);
        const barW = Math.max(1 * dpr, Math.min(step * 0.56, 3.2 * dpr));
        for (let i = 0; i < n; i++) {
          const u = n > 1 ? i / (n - 1) : 0.5;
          const v = levels[i];
          const x = bx + (i + 0.5) * step;
          const col = pal.sample(u);
          if (v > 0.004) {
            const h = v * maxH;
            const yTop = baseY - h;
            const grad = ctx.createLinearGradient(x, baseY, x, yTop);
            grad.addColorStop(0, rgba(col, alpha * 0.10));
            grad.addColorStop(0.35, rgba(col, alpha * 0.62));
            grad.addColorStop(0.86, rgba(mixRgb(col, pal.tip, 0.55), alpha * 0.94));
            grad.addColorStop(1, rgba(pal.tip, alpha));
            ctx.fillStyle = grad;
            ctx.fillRect(x - barW * 0.5, yTop, barW, h);
          }
          if (settings.artParticles && this.peaks[i] > 0.08) {
            const py = baseY - this.peaks[i] * maxH - 3.2 * dpr;
            const starA = alpha * clamp((this.peaks[i] - 0.06) * 1.4, 0, 1);
            this.drawPeakStar(ctx, x, py, (2.2 + this.peaks[i] * 2.8) * dpr, 0.85 * dpr, col, starA);
          }
        }
        return true;
      }

      if (settings.visualStyle === 'aurora-ribbon') {
        this.drawHorizonLine(ctx, bx, baseY, bw, pal, alpha * 0.36, dpr);
        const pts = [];
        const echo = [];
        const samples = 72;
        for (let i = 0; i < samples; i++) {
          const u = i / (samples - 1);
          const idx = u * (n - 1);
          const lo = Math.floor(idx);
          const hi = Math.min(n - 1, lo + 1);
          const f = idx - lo;
          const v0 = levels[Math.max(0, lo - 1)];
          const v1 = levels[lo];
          const v2 = levels[hi];
          const v3 = levels[Math.min(n - 1, hi + 1)];
          const sm = v0 * 0.16 + (v1 + (v2 - v1) * f) * 0.68 + v3 * 0.16;
          const taper = Math.pow(Math.sin(u * Math.PI), 0.38);
          const x = bx + u * bw;
          pts.push({x, y: baseY - sm * taper * maxH});
          echo.push({x, y: baseY - Math.min(1, sm * taper * 0.64) * maxH});
        }
        const trace = arr => {
          ctx.beginPath();
          ctx.moveTo(arr[0].x, arr[0].y);
          for (let i = 1; i < arr.length - 1; i++) {
            ctx.quadraticCurveTo(arr[i].x, arr[i].y, (arr[i].x + arr[i + 1].x) * 0.5, (arr[i].y + arr[i + 1].y) * 0.5);
          }
          ctx.lineTo(arr[arr.length - 1].x, arr[arr.length - 1].y);
        };
        const hGrad = ctx.createLinearGradient(bx, 0, bx + bw, 0);
        for (let s = 0; s <= 4; s++) {
          const u = s / 4;
          hGrad.addColorStop(u, rgba(pal.sample(u), alpha * (s === 0 || s === 4 ? 0.12 : 0.96)));
        }
        trace(pts);
        ctx.lineTo(pts[pts.length - 1].x, baseY);
        ctx.lineTo(pts[0].x, baseY);
        ctx.closePath();
        const veil = ctx.createLinearGradient(0, baseY - maxH, 0, baseY);
        veil.addColorStop(0, rgba(pal.sample(0.5), alpha * 0.56));
        veil.addColorStop(0.55, rgba(pal.sample(0.25), alpha * 0.22));
        veil.addColorStop(1, rgba(pal.sample(0.5), 0));
        ctx.fillStyle = veil;
        ctx.fill();

        trace(echo);
        ctx.strokeStyle = hGrad;
        ctx.globalAlpha = 0.5;
        ctx.lineWidth = 1.4 * dpr;
        ctx.lineCap = 'round';
        ctx.stroke();

        ctx.globalAlpha = 1;
        trace(pts);
        ctx.strokeStyle = hGrad;
        ctx.lineWidth = 2.2 * dpr;
        ctx.lineCap = 'round';
        ctx.stroke();
        return true;
      }

      if (settings.visualStyle === 'constellation') {
        const seg = this.constellationCount;
        const coords = new Array(seg);
        for (let i = 0; i < seg; i++) {
          const node = this.constellationNodes[i];
          const a = this.constellationAlpha[i];
          const x = bx + clamp(node.u + node.xJit, 0.02, 0.98) * bw;
          const y = by + bh * (0.14 + node.yOff * 0.72) - a * bh * 0.14;
          coords[i] = {x, y, a, u: node.u};
        }
        ctx.lineCap = 'round';
        for (let i = 0; i < seg - 1; i++) {
          const p = coords[i];
          const q = coords[i + 1];
          const str = Math.min(p.a, q.a);
          if (str <= 0.04) continue;
          const col = pal.sample((p.u + q.u) * 0.5);
          const lineA = clamp(str * (0.72 + beatPulse * 0.45), 0, 1) * alpha;
          ctx.strokeStyle = rgba(col, lineA * 0.38);
          ctx.lineWidth = (2.8 + beatPulse * 1.4) * dpr;
          ctx.beginPath();
          ctx.moveTo(p.x, p.y);
          ctx.lineTo(q.x, q.y);
          ctx.stroke();

          ctx.strokeStyle = rgba(mixRgb(col, pal.tip, 0.65), lineA);
          ctx.lineWidth = 0.9 * dpr;
          ctx.beginPath();
          ctx.moveTo(p.x, p.y);
          ctx.lineTo(q.x, q.y);
          ctx.stroke();
        }
        for (let i = 0; i < seg; i++) {
          const p = coords[i];
          if (p.a <= 0.05) continue;
          const col = pal.sample(p.u);
          const arm = (2.8 + p.a * 4.5 + beatPulse * 2.2) * dpr;
          this.drawPeakStar(ctx, p.x, p.y, arm, (1.0 + p.a * 0.9) * dpr, col, p.a * alpha);
        }
        return true;
      }

      if (settings.visualStyle === 'ink-mist') {
        this.drawHorizonLine(ctx, bx, baseY, bw, pal, alpha * 0.34, dpr);
        const step = bw / Math.max(1, n);
        // Frosted ink misty silhouette + translucent layered wash
        for (let pass = 0; pass < 2; pass++) {
          const isBlur = pass === 0;
          ctx.beginPath();
          ctx.moveTo(bx, baseY);
          for (let i = 0; i < n; i++) {
            const x = bx + (i + 0.5) * step;
            const vPrev = levels[Math.max(0, i - 1)];
            const vCur = levels[i];
            const vNext = levels[Math.min(n - 1, i + 1)];
            const sm = isBlur ? (vPrev * 0.25 + vCur * 0.5 + vNext * 0.25) : vCur;
            const h = sm * maxH * (isBlur ? 1.08 : 0.92);
            ctx.lineTo(x, baseY - h);
          }
          ctx.lineTo(bx + bw, baseY);
          ctx.closePath();
          const grad = ctx.createLinearGradient(0, baseY - maxH, 0, baseY);
          if (isBlur) {
            grad.addColorStop(0, rgba(pal.accent, alpha * 0.42));
            grad.addColorStop(0.55, rgba(pal.line, alpha * 0.20));
            grad.addColorStop(1, rgba(pal.line, 0));
          } else {
            grad.addColorStop(0, rgba(pal.tip, alpha * 0.84));
            grad.addColorStop(0.28, rgba(pal.sample(0.18), alpha * 0.54));
            grad.addColorStop(0.85, rgba([26, 30, 38], alpha * 0.48));
            grad.addColorStop(1, rgba([18, 22, 28], 0));
          }
          ctx.fillStyle = grad;
          ctx.fill();
        }
        // Fine luminous rim crest
        ctx.beginPath();
        for (let i = 0; i < n; i++) {
          const x = bx + (i + 0.5) * step;
          const y = baseY - levels[i] * maxH * 0.92;
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.strokeStyle = rgba(pal.tip, alpha * 0.88);
        ctx.lineWidth = 1.25 * dpr;
        ctx.stroke();

        if (settings.artParticles) {
          for (const em of this.embers) {
            const ex = bx + em.x * bw;
            const ey = by + em.y * bh;
            const tw = 0.45 + 0.55 * Math.sin(timeSec * 3.1 + em.phase);
            const col = em.phase > 3.8 ? pal.accent : pal.tip;
            ctx.fillStyle = rgba(col, alpha * tw * 0.72);
            ctx.beginPath();
            ctx.arc(ex, ey, em.r * dpr, 0, Math.PI * 2);
            ctx.fill();
          }
        }
        return true;
      }

      if (settings.visualStyle === 'silver-filament') {
        this.drawHorizonLine(ctx, bx, baseY, bw, pal, alpha * 0.52, dpr);
        const step = bw / Math.max(1, n);
        const filW = Math.max(0.85 * dpr, Math.min(step * 0.36, 1.8 * dpr));
        for (let i = 0; i < n; i++) {
          const u = n > 1 ? i / (n - 1) : 0.5;
          const v = levels[i];
          if (v <= 0.004) continue;
          const x = bx + (i + 0.5) * step;
          const h = v * maxH;
          const yTop = baseY - h;
          const col = pal.sample(u);
          const grad = ctx.createLinearGradient(x, baseY, x, yTop);
          grad.addColorStop(0, rgba(col, alpha * 0.08));
          grad.addColorStop(0.55, rgba(col, alpha * 0.62));
          grad.addColorStop(1, rgba(pal.tip, alpha));
          ctx.fillStyle = grad;
          ctx.fillRect(x - filW * 0.5, yTop, filW, h);
          // Crisp needle tip highlight
          ctx.fillStyle = rgba(pal.tip, alpha);
          ctx.fillRect(x - filW * 0.85, yTop - 1.2 * dpr, filW * 1.7, 2.2 * dpr);
        }
        if (settings.artParticles) {
          for (const em of this.embers) {
            const ex = bx + em.x * bw;
            const ey = by + em.y * bh * 0.85;
            const tw = 0.35 + 0.65 * Math.sin(timeSec * 3.8 + em.phase);
            ctx.fillStyle = rgba(em.phase > 4.2 ? pal.accent : pal.tip, alpha * tw * 0.68);
            ctx.fillRect(ex - 0.8 * dpr, ey - 0.8 * dpr, 1.6 * dpr, 1.6 * dpr);
          }
        }
        return true;
      }

      return false;
    }
  }

  window.MuseSpectrumArtistic = ArtisticRenderer;
})();
