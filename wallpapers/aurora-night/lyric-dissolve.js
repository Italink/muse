(() => {
  'use strict';

  const MAX_ACTIVE_EFFECTS = 3;
  const MAX_PARTICLES_PER_LINE = 520;
  const MIN_PARTICLES_PER_LINE = 140;
  const SWEEP_BUCKETS = 64;

  const DRIFT_PALETTE = [
    [244, 250, 255],
    [192, 232, 255],
    [124, 243, 214],
    [176, 240, 244],
    [198, 168, 255]
  ];

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));

  function hash2D(ix, iy) {
    let n = (Math.imul(ix, 374761393) + Math.imul(iy, 668265263)) | 0;
    n = Math.imul(n ^ (n >>> 13), 1274126177);
    return ((n ^ (n >>> 16)) >>> 0) / 4294967296;
  }

  function valueNoise(x, y) {
    const ix = Math.floor(x);
    const iy = Math.floor(y);
    const fx = x - ix;
    const fy = y - iy;
    const ux = fx * fx * (3 - 2 * fx);
    const uy = fy * fy * (3 - 2 * fy);
    const a = hash2D(ix, iy);
    const b = hash2D(ix + 1, iy);
    const c = hash2D(ix, iy + 1);
    const d = hash2D(ix + 1, iy + 1);
    return a + (b - a) * ux + (c - a) * uy + (a - b - c + d) * ux * uy;
  }

  function organicNoise(x, y) {
    return valueNoise(x, y) * 0.68 + valueNoise(x * 2.13 + 7.4, y * 2.13 - 3.1) * 0.32;
  }

  function mixRgb(a, b, t) {
    return [
      Math.round(a[0] + (b[0] - a[0]) * t),
      Math.round(a[1] + (b[1] - a[1]) * t),
      Math.round(a[2] + (b[2] - a[2]) * t)
    ];
  }

  function measureDomGlyphs(element) {
    const textNode = element.firstChild;
    if (!textNode || textNode.nodeType !== Node.TEXT_NODE) return null;
    const raw = textNode.nodeValue || '';
    if (!raw.length) return null;

    const range = document.createRange();
    range.selectNodeContents(textNode);
    const fullRect = range.getBoundingClientRect();
    if (fullRect.width < 2 || fullRect.height < 2) return null;

    const glyphs = [];
    let offset = 0;
    for (const ch of raw) {
      const nextOffset = offset + ch.length;
      if (ch.trim()) {
        range.setStart(textNode, offset);
        range.setEnd(textNode, nextOffset);
        const r = range.getBoundingClientRect();
        if (r.width > 0.2 && r.height > 0.2) {
          glyphs.push({
            ch,
            left: r.left,
            top: r.top,
            width: r.width,
            height: r.height
          });
        }
      }
      offset = nextOffset;
    }
    range.detach?.();

    if (!glyphs.length) return null;
    return {fullRect, glyphs};
  }

  function createRng(seed) {
    let state = (seed >>> 0) || 1;
    return () => {
      state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
      return state / 4294967296;
    };
  }

  function hashText(text, salt) {
    let h = (2166136261 ^ salt) >>> 0;
    for (let i = 0; i < text.length; i++) {
      h ^= text.charCodeAt(i);
      h = Math.imul(h, 16777619) >>> 0;
    }
    return h || 1;
  }

  function samplePairs(pairs, count, rng) {
    const total = pairs.length / 2;
    if (count <= 0 || total === 0) return [];
    if (count >= total) return pairs.slice();
    const out = [];
    const stride = total / count;
    for (let k = 0; k < count; k++) {
      const idx = Math.min(total - 1, Math.floor((k + rng()) * stride));
      out.push(pairs[idx * 2], pairs[idx * 2 + 1]);
    }
    return out;
  }

  function createDissolveEngine(canvas) {
    const ctx = canvas.getContext('2d');
    let dpr = 1;
    let width = 1;
    let height = 1;
    const effects = [];
    let particlesSpawnedTotal = 0;
    let spawnSerial = 0;
    let lastSpawnStats = null;

    function resize(maxDpr) {
      dpr = Math.min(window.devicePixelRatio || 1, maxDpr);
      const rect = canvas.getBoundingClientRect();
      const vw = Math.max(1, rect.width || window.innerWidth);
      const vh = Math.max(1, rect.height || window.innerHeight);
      width = Math.max(1, Math.round(vw * dpr));
      height = Math.max(1, Math.round(vh * dpr));
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
      }
    }

    function clear() {
      effects.length = 0;
      ctx.clearRect(0, 0, width, height);
    }

    function spawn(text, element, stageScale) {
      if (!text || !element) return false;
      const fxRect = canvas.getBoundingClientRect();
      if (fxRect.width < 4 || fxRect.height < 4) return false;
      const scaleX = width / fxRect.width;
      const scaleY = height / fxRect.height;

      const measured = measureDomGlyphs(element);
      const elRect = element.getBoundingClientRect();
      const baseRect = measured ? measured.fullRect : elRect;
      if (baseRect.width < 4 || baseRect.height < 4) return false;

      const style = getComputedStyle(element);
      const fontSize = parseFloat(style.fontSize) || 22;
      const fontWeight = style.fontWeight || '200';
      const fontStyle = style.fontStyle || 'normal';
      const fontFamily = style.fontFamily || 'sans-serif';

      const padCss = Math.ceil(fontSize * 0.45);
      const originX = baseRect.left - padCss;
      const originY = baseRect.top - padCss;
      const boxW = Math.ceil(baseRect.width + padCss * 2);
      const boxH = Math.ceil(baseRect.height + padCss * 2);
      const tw = Math.max(2, Math.round(boxW * scaleX));
      const th = Math.max(2, Math.round(boxH * scaleY));

      const off = document.createElement('canvas');
      off.width = tw;
      off.height = th;
      const octx = off.getContext('2d', {willReadFrequently: true});
      octx.clearRect(0, 0, tw, th);
      octx.save();
      octx.scale(scaleX, scaleY);
      octx.font = `${fontStyle} ${fontWeight} ${fontSize}px ${fontFamily}`;
      octx.textAlign = 'left';
      octx.textBaseline = 'middle';
      octx.fillStyle = 'rgba(236, 247, 255, 0.96)';

      if (measured && measured.glyphs.length) {
        // Draw each character at its exact DOM Range left/center coordinates without shadow blur bloat.
        for (const g of measured.glyphs) {
          const drawX = g.left - originX;
          const cy = g.top - originY + g.height * 0.5;
          octx.fillText(g.ch, drawX, cy, Math.max(1, g.width));
        }
      } else {
        octx.textAlign = 'center';
        octx.fillText(text, boxW * 0.5, boxH * 0.5, baseRect.width);
      }
      octx.restore();

      let imgData;
      try {
        imgData = octx.getImageData(0, 0, tw, th);
      } catch (_err) {
        return false;
      }

      const data = imgData.data;
      let minX = tw;
      let maxX = 0;
      const solidPixels = [];

      for (let py = 0; py < th; py++) {
        const rowOffset = py * tw * 4;
        for (let px = 0; px < tw; px++) {
          const a = data[rowOffset + px * 4 + 3];
          if (a >= 24) {
            if (px < minX) minX = px;
            if (px > maxX) maxX = px;
            solidPixels.push(px, py, a);
          }
        }
      }

      if (solidPixels.length < 18) return false;

      const spanX = Math.max(1, maxX - minX);
      const buckets = Array.from({length: SWEEP_BUCKETS}, () => []);
      const coreBuckets = Array.from({length: SWEEP_BUCKETS}, () => []);
      let totalCore = 0;

      // Partition every stroke pixel by left-to-right wind sweep + organic noise.
      const noiseScale = 0.085 / Math.max(0.75, scaleX);
      for (let i = 0; i < solidPixels.length; i += 3) {
        const px = solidPixels[i];
        const py = solidPixels[i + 1];
        const a = solidPixels[i + 2];
        const u = (px - minX) / spanX;
        const n = organicNoise(px * noiseScale, py * noiseScale);
        const vBias = (1 - py / Math.max(1, th)) * 0.07;
        const trigger = clamp(u * 0.76 + n * 0.28 - vBias, 0, 0.999);
        const bucketIdx = Math.min(SWEEP_BUCKETS - 1, Math.floor(trigger * SWEEP_BUCKETS));
        buckets[bucketIdx].push(px, py);
        if (a >= 56) {
          coreBuckets[bucketIdx].push(px, py);
          totalCore++;
        }
      }

      if (totalCore < 4) return false;

      // Distribute particle budget proportionally across every bucket from 0% to 100% width so the right side never starves.
      const targetParticles = clamp(
        Math.round(baseRect.width * 1.15),
        MIN_PARTICLES_PER_LINE,
        MAX_PARTICLES_PER_LINE
      );
      const rng = createRng(hashText(text, ++spawnSerial));
      const spawnBuckets = Array.from({length: SWEEP_BUCKETS}, () => []);
      let budgetCarry = 0;
      for (let b = 0; b < SWEEP_BUCKETS; b++) {
        const bCore = coreBuckets[b];
        if (!bCore.length) continue;
        const exact = (targetParticles * (bCore.length / 2)) / totalCore + budgetCarry;
        const take = Math.floor(exact);
        budgetCarry = exact - take;
        if (take > 0) {
          spawnBuckets[b] = samplePairs(bCore, take, rng);
        }
      }

      const screenLeft = (originX - fxRect.left) * scaleX;
      const screenTop = (originY - fxRect.top) * scaleY;

      lastSpawnStats = {
        text,
        domLeft: Number(baseRect.left.toFixed(1)),
        domRight: Number(baseRect.right.toFixed(1)),
        domWidth: Number(baseRect.width.toFixed(1)),
        inkLeft: Number((originX + minX / scaleX).toFixed(1)),
        inkRight: Number((originX + maxX / scaleX).toFixed(1)),
        targetParticles,
        totalCore
      };

      effects.push({
        canvas: off,
        ctx: octx,
        imgData,
        buckets,
        spawnBuckets,
        nextBucket: 0,
        tw,
        th,
        screenLeft,
        screenTop,
        scaleX,
        scaleY,
        stageScale: clamp(stageScale || 1, 0.65, 1.5),
        elapsed: 0,
        sweepDuration: 0.44,
        particles: [],
        glyphDone: false,
        dirtyCanvas: false,
        rng
      });

      while (effects.length > MAX_ACTIVE_EFFECTS) {
        effects.shift();
      }
      return true;
    }

    function spawnParticleFromPixel(effect, px, py, driftX, driftY) {
      const rng = effect.rng;
      const s = effect.stageScale * effect.scaleX;
      const isStar = rng() < 0.145;
      const tint = DRIFT_PALETTE[Math.floor(rng() * DRIFT_PALETTE.length)];
      const speedMul = 0.72 + rng() * 0.88;

      // Upper-right breeze drift away from the portrait and aurora tail into the open dark midnight sky.
      const vx = (40 + rng() * 64) * speedMul * s;
      const vy = -(22 + rng() * 48) * speedMul * s;
      const life = isStar ? 1.0 + rng() * 0.58 : 0.8 + rng() * 0.6;

      effect.particles.push({
        x: effect.screenLeft + driftX + px,
        y: effect.screenTop + driftY + py,
        vx,
        vy,
        ax: (16 + rng() * 22) * s,
        ay: -(12 + rng() * 18) * s,
        age: 0,
        life,
        isStar,
        size: isStar ? (2.1 + rng() * 1.9) * effect.scaleX : (0.65 + rng() * 0.8) * effect.scaleX,
        coreR: isStar ? (0.62 + rng() * 0.42) * effect.scaleX : 0,
        phase: rng() * Math.PI * 2,
        twinkleFreq: 6.2 + rng() * 8.8,
        curlFreq: 2.0 + rng() * 2.6,
        curlAmp: (11 + rng() * 16) * s,
        tint
      });
      particlesSpawnedTotal++;
    }

    function drawStarParticle(p, rgb, alpha, pxScale) {
      const arm = p.size * (0.65 + 0.55 * Math.sin(clamp(p.age / p.life, 0, 1) * Math.PI));
      const thin = Math.max(0.55 * pxScale, p.coreR * 0.62);
      const haloR = arm * 0.9;

      const halo = ctx.createRadialGradient(p.x, p.y, 0, p.x, p.y, haloR);
      halo.addColorStop(0, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(alpha * 0.36, 0, 0.7).toFixed(3)})`);
      halo.addColorStop(1, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},0)`);
      ctx.fillStyle = halo;
      ctx.beginPath();
      ctx.arc(p.x, p.y, haloR, 0, Math.PI * 2);
      ctx.fill();

      ctx.save();
      ctx.translate(p.x, p.y);
      const hGrad = ctx.createLinearGradient(-arm, 0, arm, 0);
      hGrad.addColorStop(0, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},0)`);
      hGrad.addColorStop(0.5, `rgba(252,254,255,${clamp(alpha * 0.92, 0, 0.98).toFixed(3)})`);
      hGrad.addColorStop(1, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},0)`);
      ctx.fillStyle = hGrad;
      ctx.fillRect(-arm, -thin * 0.5, arm * 2, thin);

      const vGrad = ctx.createLinearGradient(0, -arm, 0, arm);
      vGrad.addColorStop(0, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},0)`);
      vGrad.addColorStop(0.5, `rgba(252,254,255,${clamp(alpha * 0.92, 0, 0.98).toFixed(3)})`);
      vGrad.addColorStop(1, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},0)`);
      ctx.fillStyle = vGrad;
      ctx.fillRect(-thin * 0.5, -arm, thin, arm * 2);

      ctx.fillStyle = `rgba(255,255,255,${clamp(alpha * 0.96, 0, 1).toFixed(3)})`;
      ctx.beginPath();
      ctx.arc(0, 0, p.coreR, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();
    }

    function draw(dtMs, warmup = false) {
      if (!effects.length) return false;

      const dt = clamp(dtMs, 0, 100) / 1000;
      const drag = Math.pow(0.986, dt * 60);
      if (!warmup) ctx.clearRect(0, 0, width, height);

      for (let eIdx = effects.length - 1; eIdx >= 0; eIdx--) {
        const eff = effects[eIdx];
        eff.elapsed += dt;

        // 1) Advance organic erosion front one time-bucket slice at a time.
        if (!eff.glyphDone) {
          const targetProgress = clamp(eff.elapsed / eff.sweepDuration, 0, 1);
          const targetBucket = Math.min(SWEEP_BUCKETS, Math.ceil(targetProgress * SWEEP_BUCKETS));
          const driftX = eff.elapsed * 14 * eff.stageScale * eff.scaleX;
          const driftY = -eff.elapsed * 18 * eff.stageScale * eff.scaleY;
          const data = eff.imgData.data;
          let dirty = false;

          while (eff.nextBucket < targetBucket) {
            const bucket = eff.buckets[eff.nextBucket];
            for (let i = 0; i < bucket.length; i += 2) {
              const idx = (bucket[i + 1] * eff.tw + bucket[i]) * 4;
              data[idx + 3] = 0;
            }
            const spawns = eff.spawnBuckets[eff.nextBucket];
            for (let i = 0; i < spawns.length; i += 2) {
              spawnParticleFromPixel(eff, spawns[i], spawns[i + 1], driftX, driftY);
            }
            eff.nextBucket++;
            dirty = true;
          }

          // Subtle luminous frost-edge highlight on the very next frontier bucket before it breaks away.
          if (eff.nextBucket < SWEEP_BUCKETS) {
            const edge = eff.buckets[eff.nextBucket];
            for (let i = 0; i < edge.length; i += 2) {
              const idx = (edge[i + 1] * eff.tw + edge[i]) * 4;
              if (data[idx + 3] > 32) {
                data[idx] = 210;
                data[idx + 1] = 250;
                data[idx + 2] = 248;
                data[idx + 3] = Math.min(255, Math.round(data[idx + 3] * 1.15));
              }
            }
            dirty = true;
          } else {
            eff.glyphDone = true;
          }

          if (dirty) eff.dirtyCanvas = true;
          if (!warmup) {
            if (eff.dirtyCanvas) {
              eff.ctx.putImageData(eff.imgData, 0, 0);
              eff.dirtyCanvas = false;
            }
            if (!eff.glyphDone) {
              ctx.save();
              ctx.globalAlpha = clamp(Math.pow(1 - targetProgress, 0.72), 0, 1);
              ctx.drawImage(eff.canvas, eff.screenLeft + driftX, eff.screenTop + driftY);
              ctx.restore();
            }
          }
        }

        // 2) Update and render drifting stardust + pinpoint 4-point star glints.
        const list = eff.particles;
        if (!warmup) {
          ctx.save();
          ctx.globalCompositeOperation = 'lighter';
        }
        for (let i = list.length - 1; i >= 0; i--) {
          const p = list[i];
          p.age += dt;
          if (p.age >= p.life) {
            list[i] = list[list.length - 1];
            list.pop();
            continue;
          }

          const t = p.age / p.life;
          const curl = Math.sin(p.age * p.curlFreq + p.phase) * p.curlAmp;
          p.vx = (p.vx + p.ax * dt) * drag;
          p.vy = (p.vy + (p.ay + curl) * dt) * drag;
          p.x += p.vx * dt;
          p.y += p.vy * dt;

          if (warmup) continue;

          const fadeIn = clamp(t / 0.1, 0, 1);
          const fadeOut = Math.pow(1 - t, 1.25);
          const twinkle = 0.65 + 0.35 * Math.sin(p.age * p.twinkleFreq + p.phase);
          const alpha = clamp(fadeIn * fadeOut * twinkle, 0, 0.98);
          if (alpha < 0.02) continue;

          const rgb = mixRgb([248, 252, 255], p.tint, clamp(t * 1.3, 0, 1));
          if (p.isStar) {
            drawStarParticle(p, rgb, alpha, eff.scaleX);
          } else {
            const rad = Math.max(0.5 * eff.scaleX, p.size * (1 - t * 0.38));
            ctx.fillStyle = `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${alpha.toFixed(3)})`;
            ctx.beginPath();
            ctx.arc(p.x, p.y, rad, 0, Math.PI * 2);
            ctx.fill();
          }
        }
        if (!warmup) ctx.restore();

        if (eff.glyphDone && list.length === 0) {
          effects.splice(eIdx, 1);
        }
      }

      if (!effects.length) {
        if (!warmup) ctx.clearRect(0, 0, width, height);
        return false;
      }
      return true;
    }

    function active() {
      return effects.length > 0;
    }

    function state() {
      let liveParticles = 0;
      for (const eff of effects) liveParticles += eff.particles.length;
      return {
        activeEffects: effects.length,
        liveParticles,
        particlesSpawnedTotal,
        lastSpawnStats
      };
    }

    return Object.freeze({resize, clear, spawn, draw, active, state});
  }

  window.museAuroraDissolve = Object.freeze({createDissolveEngine});
})();
