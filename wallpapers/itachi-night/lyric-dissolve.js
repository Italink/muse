(() => {
  'use strict';

  const MAX_ACTIVE_EFFECTS = 3;
  const MAX_DUST_PER_LINE = 110;
  const MIN_DUST_PER_LINE = 48;
  const SWEEP_BUCKETS = 64;

  const ASH_PALETTE = [
    [214, 222, 234],
    [168, 178, 194],
    [122, 132, 148]
  ];

  const EMBER_PALETTE = [
    [226, 48, 60],
    [194, 30, 42],
    [244, 96, 86],
    [164, 22, 34]
  ];

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
  const smoothstep = (lo, hi, x) => {
    const t = clamp((x - lo) / Math.max(hi - lo, 1e-6), 0, 1);
    return t * t * (3 - 2 * t);
  };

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
    return valueNoise(x, y) * 0.68 + valueNoise(x * 2.17 + 6.3, y * 2.17 - 4.1) * 0.32;
  }

  function mixRgb(a, b, t) {
    const k = clamp(t, 0, 1);
    return [
      Math.round(a[0] + (b[0] - a[0]) * k),
      Math.round(a[1] + (b[1] - a[1]) * k),
      Math.round(a[2] + (b[2] - a[2]) * k)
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

  function featherSpineY(t, arch) {
    return -Math.sin(t * Math.PI) * arch;
  }

  // Solid volumetric shaded grey crow feather with zero wireframe outline strokes.
  function drawShadedGreyFeather(targetCtx, f, alpha, awaken, pxScale) {
    const tNorm = f.age / Math.max(0.001, f.life);
    const unfurl = 0.42 + 0.58 * smoothstep(0, 0.14, tNorm);
    const len = f.length * unfurl;
    const halfW = len * f.widthRatio;
    const arch = len * f.archRatio;
    const roll = Math.cos(f.age * f.rollFreq + f.rollPhase);
    const scaleY = (roll >= 0 ? 1 : -1) * (0.38 + 0.62 * Math.abs(roll));
    // Dynamic lighting angle: brighter when feather face tilts toward moonlight.
    const lightCatch = 0.58 + 0.42 * Math.abs(roll);

    const x0 = -len * 0.54;
    const vaneStart = -len * 0.28;
    const vaneLen = len * 0.84;

    const ptAt = (u, offsetY) => ({
      x: vaneStart + u * vaneLen,
      y: featherSpineY(u, arch) + offsetY
    });

    const upperWidth = u => {
      const env = Math.pow(Math.sin(Math.pow(clamp(u, 0, 1), 0.78) * Math.PI), 0.86);
      const notch = Math.exp(-Math.pow((u - f.notchTop) / 0.028, 2)) * 0.68;
      return halfW * 0.68 * env * (1 - notch);
    };

    const lowerWidth = u => {
      const env = Math.pow(Math.sin(Math.pow(clamp(u, 0, 1), 0.64) * Math.PI), 0.82);
      const n1 = Math.exp(-Math.pow((u - f.notchBot1) / 0.026, 2)) * 0.74;
      const n2 = Math.exp(-Math.pow((u - f.notchBot2) / 0.030, 2)) * 0.60;
      return halfW * 1.18 * env * (1 - n1) * (1 - n2);
    };

    targetCtx.save();
    targetCtx.translate(f.x, f.y);
    targetCtx.rotate(f.angle);
    targetCtx.scale(1, scaleY);

    // Subtle soft volumetric shadow-light bloom behind the feather for atmospheric depth.
    const glowR = len * 0.58;
    const crimsonMix = clamp(Math.max(awaken * 0.55, (f.crimsonTint || 0) * 0.65), 0, 0.85);
    const auraRgb = mixRgb([142, 152, 170], [186, 48, 58], crimsonMix * 0.6);
    const aura = targetCtx.createRadialGradient(0, 0, 0, 0, 0, glowR);
    aura.addColorStop(0, `rgba(${auraRgb[0]},${auraRgb[1]},${auraRgb[2]},${(alpha * 0.16 * lightCatch).toFixed(3)})`);
    aura.addColorStop(1, `rgba(${auraRgb[0]},${auraRgb[1]},${auraRgb[2]},0)`);
    targetCtx.fillStyle = aura;
    targetCtx.beginPath();
    targetCtx.arc(0, 0, glowR, 0, Math.PI * 2);
    targetCtx.fill();

    // Solid silhouette path (upper sunlit vane + notched lower shadowed vane).
    const steps = 24;
    const upperPts = [];
    const lowerPts = [];
    for (let i = 0; i <= steps; i++) {
      const u = i / steps;
      upperPts.push(ptAt(u, -upperWidth(u)));
      lowerPts.push(ptAt(u, lowerWidth(u)));
    }

    // 1. Upper moonlit-grey half-vane (receives soft directional top moonlight).
    targetCtx.beginPath();
    targetCtx.moveTo(upperPts[0].x, upperPts[0].y);
    for (let i = 1; i <= steps; i++) {
      targetCtx.lineTo(upperPts[i].x, upperPts[i].y);
    }
    for (let i = steps; i >= 0; i--) {
      const u = i / steps;
      const spine = ptAt(u, 0);
      targetCtx.lineTo(spine.x, spine.y);
    }
    targetCtx.closePath();

    const hiGrey = mixRgb([196, 204, 216], [218, 128, 134], crimsonMix * 0.35);
    const midGrey = mixRgb([124, 132, 146], [136, 72, 80], crimsonMix * 0.35);
    const litScale = clamp(lightCatch * (f.shade || 1), 0.48, 1.15);
    const scaleC = (rgb, m) => [
      clamp(Math.round(rgb[0] * m), 16, 238),
      clamp(Math.round(rgb[1] * m), 18, 240),
      clamp(Math.round(rgb[2] * m), 22, 246)
    ];

    const cTop = scaleC(hiGrey, litScale);
    const cSpine = scaleC(midGrey, litScale * 0.92);
    const upGrad = targetCtx.createLinearGradient(vaneStart, -halfW * 0.85, vaneStart + vaneLen, halfW * 0.15);
    upGrad.addColorStop(0, `rgba(${cSpine[0]},${cSpine[1]},${cSpine[2]},${(alpha * 0.90).toFixed(3)})`);
    upGrad.addColorStop(0.42, `rgba(${cTop[0]},${cTop[1]},${cTop[2]},${(alpha * 0.96).toFixed(3)})`);
    upGrad.addColorStop(0.84, `rgba(${cSpine[0]},${cSpine[1]},${cSpine[2]},${(alpha * 0.92).toFixed(3)})`);
    upGrad.addColorStop(1, `rgba(${cTop[0]},${cTop[1]},${cTop[2]},${(alpha * 0.84).toFixed(3)})`);
    targetCtx.fillStyle = upGrad;
    targetCtx.fill();

    // 2. Lower shadowed charcoal-grey half-vane (darker tonal plane for 3D ridge volume).
    targetCtx.beginPath();
    const s0 = ptAt(0, 0);
    targetCtx.moveTo(s0.x, s0.y);
    for (let i = 1; i <= steps; i++) {
      const u = i / steps;
      const spine = ptAt(u, 0);
      targetCtx.lineTo(spine.x, spine.y);
    }
    for (let i = steps; i >= 0; i--) {
      targetCtx.lineTo(lowerPts[i].x, lowerPts[i].y);
    }
    targetCtx.closePath();

    const loNear = scaleC(mixRgb([88, 96, 110], [108, 46, 54], crimsonMix * 0.42), litScale);
    const loFar = scaleC(mixRgb([38, 44, 54], [54, 24, 30], crimsonMix * 0.45), litScale);
    const dnGrad = targetCtx.createLinearGradient(0, 0, 0, halfW * 1.2);
    dnGrad.addColorStop(0, `rgba(${loNear[0]},${loNear[1]},${loNear[2]},${(alpha * 0.94).toFixed(3)})`);
    dnGrad.addColorStop(0.65, `rgba(${loFar[0]},${loFar[1]},${loFar[2]},${(alpha * 0.92).toFixed(3)})`);
    dnGrad.addColorStop(1, `rgba(${loNear[0]},${loNear[1]},${loNear[2]},${(alpha * 0.72).toFixed(3)})`);
    targetCtx.fillStyle = dnGrad;
    targetCtx.fill();

    // 3. Soft directional specular sheen across the upper-mid vane (pure shading, no hard outline).
    targetCtx.save();
    targetCtx.beginPath();
    targetCtx.moveTo(upperPts[0].x, upperPts[0].y);
    for (let i = 1; i <= steps; i++) targetCtx.lineTo(upperPts[i].x, upperPts[i].y);
    for (let i = steps; i >= 0; i--) targetCtx.lineTo(lowerPts[i].x, lowerPts[i].y);
    targetCtx.closePath();
    targetCtx.clip();

    const sheenX = vaneStart + vaneLen * 0.46;
    const sheenY = featherSpineY(0.46, arch) - halfW * 0.34;
    const sheen = targetCtx.createRadialGradient(sheenX, sheenY, 0, sheenX, sheenY, vaneLen * 0.46);
    sheen.addColorStop(0, `rgba(232, 238, 248, ${(alpha * 0.36 * lightCatch).toFixed(3)})`);
    sheen.addColorStop(1, 'rgba(232, 238, 248, 0)');
    targetCtx.fillStyle = sheen;
    targetCtx.fillRect(vaneStart - 2, -halfW * 1.4, vaneLen + 4, halfW * 2.8);
    targetCtx.restore();

    // 4. Tapered solid quill stem (calamus) merging softly into the shaded central ridge.
    const tipPt = ptAt(0.92, 0);
    const midPt = ptAt(0.45, 0);
    targetCtx.beginPath();
    targetCtx.moveTo(x0, s0.y + arch * 0.14);
    targetCtx.quadraticCurveTo(midPt.x, midPt.y, tipPt.x, tipPt.y);
    targetCtx.strokeStyle = `rgba(210, 218, 230, ${(alpha * 0.56 * lightCatch).toFixed(3)})`;
    targetCtx.lineWidth = Math.max(0.55, 0.72 * pxScale);
    targetCtx.lineCap = 'round';
    targetCtx.stroke();

    targetCtx.restore();
  }

  function createDissolveEngine(canvas) {
    const ctx = canvas.getContext('2d');
    let dpr = 1;
    let width = 1;
    let height = 1;
    const effects = [];
    let particlesSpawnedTotal = 0;
    let feathersSpawnedTotal = 0;
    let spawnSerial = 0;
    let lastSpawnStats = null;

    function resize(maxDpr) {
      dpr = Math.min(window.devicePixelRatio || 1, maxDpr || 1.5);
      const rect = canvas.getBoundingClientRect();
      const vw = Math.max(1, rect.width || window.innerWidth);
      const vh = Math.max(1, rect.height || window.innerHeight);
      width = Math.max(1, Math.round(vw * dpr));
      height = Math.max(1, Math.round(vh * dpr));
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
        effects.length = 0;
      }
    }

    function clear() {
      effects.length = 0;
      ctx.clearRect(0, 0, width, height);
    }

    function spawn(text, element, stageScale, awakening = 0) {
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
      const fontSize = parseFloat(style.fontSize) || 21.5;
      const fontWeight = style.fontWeight || '300';
      const fontStyle = style.fontStyle || 'normal';
      const fontFamily = style.fontFamily || 'serif';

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
      octx.fillStyle = 'rgba(236, 242, 250, 0.94)';

      if (measured && measured.glyphs.length) {
        for (const g of measured.glyphs) {
          const drawX = g.left - originX;
          const cy = g.top - originY + g.height * 0.5;
          octx.fillText(g.ch, drawX, cy, Math.max(1, g.width));
        }
      } else {
        octx.fillText(text, padCss, boxH * 0.5, baseRect.width);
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

      // Erode from right to left along the leftward night wind sweeping Itachi's hair.
      const noiseScale = 0.088 / Math.max(0.75, scaleX);
      for (let i = 0; i < solidPixels.length; i += 3) {
        const px = solidPixels[i];
        const py = solidPixels[i + 1];
        const a = solidPixels[i + 2];
        const u = (px - minX) / spanX;
        const n = organicNoise(px * noiseScale, py * noiseScale);
        const vBias = (1 - py / Math.max(1, th)) * 0.06;
        const trigger = clamp((1 - u) * 0.72 + n * 0.30 - vBias, 0, 0.999);
        const bucketIdx = Math.min(SWEEP_BUCKETS - 1, Math.floor(trigger * SWEEP_BUCKETS));
        buckets[bucketIdx].push(px, py);
        if (a >= 52) {
          coreBuckets[bucketIdx].push(px, py);
          totalCore++;
        }
      }

      if (totalCore < 4) return false;

      const rng = createRng(hashText(text, ++spawnSerial));
      const targetDust = clamp(
        Math.round(baseRect.width * 0.28),
        MIN_DUST_PER_LINE,
        MAX_DUST_PER_LINE
      );
      const targetFeathers = clamp(Math.round(baseRect.width / 16), 14, 26);

      const spawnBuckets = Array.from({length: SWEEP_BUCKETS}, () => []);
      const featherBuckets = Array.from({length: SWEEP_BUCKETS}, () => []);

      let dustCarry = 0;
      let featherCarry = 0;
      for (let b = 0; b < SWEEP_BUCKETS; b++) {
        const bCore = coreBuckets[b];
        if (!bCore.length) continue;
        const share = (bCore.length / 2) / totalCore;

        const exactDust = targetDust * share + dustCarry;
        const takeDust = Math.floor(exactDust);
        dustCarry = exactDust - takeDust;
        if (takeDust > 0) {
          spawnBuckets[b] = samplePairs(bCore, takeDust, rng);
        }

        const exactFeathers = targetFeathers * share + featherCarry;
        const takeFeathers = Math.floor(exactFeathers);
        featherCarry = exactFeathers - takeFeathers;
        if (takeFeathers > 0) {
          featherBuckets[b] = samplePairs(bCore, takeFeathers, rng);
        }
      }

      const screenLeft = (originX - fxRect.left) * scaleX;
      const screenTop = (originY - fxRect.top) * scaleY;

      lastSpawnStats = {
        text,
        domLeft: Number(baseRect.left.toFixed(1)),
        domRight: Number(baseRect.right.toFixed(1)),
        domWidth: Number(baseRect.width.toFixed(1)),
        targetDust,
        targetFeathers,
        totalCore
      };

      effects.push({
        canvas: off,
        ctx: octx,
        imgData,
        buckets,
        spawnBuckets,
        featherBuckets,
        nextBucket: 0,
        tw,
        th,
        screenLeft,
        screenTop,
        scaleX,
        scaleY,
        stageScale: clamp(stageScale || 1, 0.65, 1.5),
        awaken: clamp(awakening || 0, 0, 1),
        elapsed: 0,
        sweepDuration: 0.48,
        feathers: [],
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

    function spawnCrowFeather(effect, px, py, driftX, driftY) {
      const rng = effect.rng;
      const s = effect.stageScale * effect.scaleX;
      const isHero = rng() < 0.44;
      // 1/3 refined cinema scale: 14-22px hero feathers and 9-14px mid feathers.
      const lengthPx = isHero
        ? (14 + rng() * 8) * s
        : (9 + rng() * 5) * s;
      const widthRatio = 0.17 + rng() * 0.05;
      const archRatio = (0.08 + rng() * 0.06) * (rng() < 0.5 ? 1 : -1);

      const speedMul = isHero ? (0.80 + rng() * 0.52) : (0.68 + rng() * 0.72);
      const vx = -(50 + rng() * 68) * speedMul * s;
      const vy = -(18 + rng() * 38) * speedMul * s + (rng() - 0.5) * 12 * s;
      const life = isHero ? (1.55 + rng() * 0.65) : (1.25 + rng() * 0.55);

      effect.feathers.push({
        x: effect.screenLeft + driftX + px,
        y: effect.screenTop + driftY + py,
        vx,
        vy,
        ax: -(16 + rng() * 22) * s,
        ay: -(6 + rng() * 12) * s,
        age: 0,
        life,
        length: lengthPx,
        widthRatio,
        archRatio,
        notchTop: 0.42 + rng() * 0.24,
        notchBot1: 0.30 + rng() * 0.22,
        notchBot2: 0.62 + rng() * 0.18,
        shade: 0.76 + rng() * 0.36,
        angle: -0.45 + (rng() - 0.5) * 1.2,
        angVel: (rng() - 0.5) * 2.4,
        rollPhase: rng() * Math.PI * 2,
        rollFreq: 2.3 + rng() * 2.2,
        swayPhase: rng() * Math.PI * 2,
        swayFreq: 2.0 + rng() * 2.1,
        swayAmp: (14 + rng() * 20) * s,
        crimsonTint: rng() < (0.12 + effect.awaken * 0.42) ? (0.35 + rng() * 0.55) : 0
      });
      feathersSpawnedTotal++;
    }

    function spawnDustFromPixel(effect, px, py, driftX, driftY) {
      const rng = effect.rng;
      const s = effect.stageScale * effect.scaleX;
      const emberChance = 0.22 + effect.awaken * 0.30;
      const kind = rng() < emberChance ? 'ember' : 'ash';

      const speedMul = 0.72 + rng() * 0.90;
      const vx = -(48 + rng() * 78) * speedMul * s;
      const vy = -(18 + rng() * 38) * speedMul * s + (rng() - 0.5) * 14 * s;
      const life = kind === 'ember' ? (0.85 + rng() * 0.52) : (0.68 + rng() * 0.46);
      const tint = kind === 'ember'
        ? EMBER_PALETTE[Math.floor(rng() * EMBER_PALETTE.length)]
        : ASH_PALETTE[Math.floor(rng() * ASH_PALETTE.length)];

      effect.particles.push({
        x: effect.screenLeft + driftX + px,
        y: effect.screenTop + driftY + py,
        vx,
        vy,
        ax: -(22 + rng() * 26) * s,
        ay: -(9 + rng() * 13) * s,
        age: 0,
        life,
        kind,
        size: kind === 'ember'
          ? (0.85 + rng() * 0.85) * effect.scaleX
          : (0.55 + rng() * 0.72) * effect.scaleX,
        phase: rng() * Math.PI * 2,
        curlFreq: 2.4 + rng() * 2.8,
        curlAmp: (11 + rng() * 16) * s,
        tint
      });
      particlesSpawnedTotal++;
    }

    function drawEmberParticle(p, rgb, alpha, pxScale) {
      const coreR = p.size * 0.72;
      const haloR = coreR * 3.1;
      const halo = ctx.createRadialGradient(p.x, p.y, 0, p.x, p.y, haloR);
      halo.addColorStop(0, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(alpha * 0.52, 0, 0.82).toFixed(3)})`);
      halo.addColorStop(1, `rgba(${rgb[0]},${rgb[1]},${rgb[2]},0)`);
      ctx.fillStyle = halo;
      ctx.beginPath();
      ctx.arc(p.x, p.y, haloR, 0, Math.PI * 2);
      ctx.fill();

      const speed = Math.hypot(p.vx, p.vy) || 1;
      const tailLen = clamp(speed * 0.024, 1.4 * pxScale, 4.8 * pxScale);
      const tx = p.x - (p.vx / speed) * tailLen;
      const ty = p.y - (p.vy / speed) * tailLen;
      ctx.strokeStyle = `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(alpha * 0.76, 0, 0.94).toFixed(3)})`;
      ctx.lineWidth = Math.max(0.6, coreR * 1.1);
      ctx.lineCap = 'round';
      ctx.beginPath();
      ctx.moveTo(p.x, p.y);
      ctx.lineTo(tx, ty);
      ctx.stroke();

      ctx.fillStyle = `rgba(255, 224, 218, ${clamp(alpha * 0.9, 0, 1).toFixed(3)})`;
      ctx.beginPath();
      ctx.arc(p.x, p.y, Math.max(0.45 * pxScale, coreR * 0.56), 0, Math.PI * 2);
      ctx.fill();
    }

    function draw(dtMs, awakening = 0, warmup = false) {
      if (!effects.length) return false;

      const dt = clamp(dtMs, 0, 100) / 1000;
      const dragDust = Math.pow(0.985, dt * 60);
      const dragFeather = Math.pow(0.990, dt * 60);
      const liveAwaken = clamp(awakening || 0, 0, 1);
      if (!warmup) ctx.clearRect(0, 0, width, height);

      for (let eIdx = effects.length - 1; eIdx >= 0; eIdx--) {
        const eff = effects[eIdx];
        eff.elapsed += dt;
        const effAwaken = Math.max(eff.awaken, liveAwaken);

        if (!eff.glyphDone) {
          const targetProgress = clamp(eff.elapsed / eff.sweepDuration, 0, 1);
          const targetBucket = Math.min(SWEEP_BUCKETS, Math.ceil(targetProgress * SWEEP_BUCKETS));
          const driftX = -eff.elapsed * 16 * eff.stageScale * eff.scaleX;
          const driftY = -eff.elapsed * 6 * eff.stageScale * eff.scaleY;
          const data = eff.imgData.data;
          let dirty = false;

          while (eff.nextBucket < targetBucket) {
            const bucket = eff.buckets[eff.nextBucket];
            for (let i = 0; i < bucket.length; i += 2) {
              const idx = (bucket[i + 1] * eff.tw + bucket[i]) * 4;
              data[idx + 3] = 0;
            }
            const dustSpawns = eff.spawnBuckets[eff.nextBucket];
            for (let i = 0; i < dustSpawns.length; i += 2) {
              spawnDustFromPixel(eff, dustSpawns[i], dustSpawns[i + 1], driftX, driftY);
            }
            const featherSpawns = eff.featherBuckets[eff.nextBucket];
            for (let i = 0; i < featherSpawns.length; i += 2) {
              spawnCrowFeather(eff, featherSpawns[i], featherSpawns[i + 1], driftX, driftY);
            }
            eff.nextBucket++;
            dirty = true;
          }

          if (eff.nextBucket < SWEEP_BUCKETS) {
            const edgeRgb = mixRgb([224, 234, 248], [228, 46, 58], 0.18 + effAwaken * 0.78);
            const edge = eff.buckets[eff.nextBucket];
            for (let i = 0; i < edge.length; i += 2) {
              const idx = (edge[i + 1] * eff.tw + edge[i]) * 4;
              if (data[idx + 3] > 28) {
                data[idx] = edgeRgb[0];
                data[idx + 1] = edgeRgb[1];
                data[idx + 2] = edgeRgb[2];
                data[idx + 3] = Math.min(255, Math.round(data[idx + 3] * 1.12));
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

        const list = eff.particles;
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
          p.vx = (p.vx + p.ax * dt) * dragDust;
          p.vy = (p.vy + (p.ay + curl) * dt) * dragDust;
          p.x += p.vx * dt;
          p.y += p.vy * dt;

          if (warmup) continue;
          const alpha = clamp(smoothstep(0, 0.1, t) * Math.pow(1 - t, 1.35), 0, 0.90);
          if (alpha < 0.02) continue;

          if (p.kind === 'ember') {
            const flicker = 0.76 + 0.24 * Math.sin(p.age * 13.5 + p.phase);
            ctx.save();
            ctx.globalCompositeOperation = 'lighter';
            drawEmberParticle(p, p.tint, alpha * flicker, eff.scaleX);
            ctx.restore();
          } else {
            const rgb = mixRgb([224, 232, 242], p.tint, clamp(t * 1.4, 0, 1));
            const rad = Math.max(0.45 * eff.scaleX, p.size * (1 - t * 0.45));
            ctx.fillStyle = `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${(alpha * 0.62).toFixed(3)})`;
            ctx.beginPath();
            ctx.arc(p.x, p.y, rad, 0, Math.PI * 2);
            ctx.fill();
          }
        }

        const flist = eff.feathers;
        for (let i = flist.length - 1; i >= 0; i--) {
          const f = flist[i];
          f.age += dt;
          if (f.age >= f.life) {
            flist[i] = flist[flist.length - 1];
            flist.pop();
            continue;
          }
          const t = f.age / f.life;
          const sway = Math.sin(f.age * f.swayFreq + f.swayPhase) * f.swayAmp;
          f.vx = (f.vx + f.ax * dt) * dragFeather;
          f.vy = (f.vy + (f.ay + sway) * dt) * dragFeather;
          f.x += f.vx * dt;
          f.y += f.vy * dt;
          f.angle += (f.angVel + Math.cos(f.age * f.swayFreq + f.swayPhase) * 0.55) * dt;

          if (warmup) continue;
          const alpha = clamp(smoothstep(0, 0.12, t) * Math.pow(1 - t, 1.15), 0, 0.96);
          if (alpha < 0.02) continue;
          drawShadedGreyFeather(ctx, f, alpha, effAwaken, eff.scaleX);
        }

        if (eff.glyphDone && list.length === 0 && flist.length === 0) {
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
      let liveFeathers = 0;
      for (const eff of effects) {
        liveParticles += eff.particles.length;
        liveFeathers += eff.feathers.length;
      }
      return {
        activeEffects: effects.length,
        liveFeathers,
        liveParticles,
        feathersSpawnedTotal,
        particlesSpawnedTotal,
        lastSpawnStats
      };
    }

    return Object.freeze({resize, clear, spawn, draw, active, state});
  }

  window.museItachiDissolve = Object.freeze({createDissolveEngine, drawShadedGreyFeather});
})();
