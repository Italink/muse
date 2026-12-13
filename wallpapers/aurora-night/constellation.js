(() => {
  'use strict';

  const SRC_W = 3328;
  const SRC_H = 1920;
  const X_MIN = 0.02;
  const X_MAX = 0.98;
  const ON_LEVEL = 0.08;
  const OFF_LEVEL = 0.04;
  const OFF_HOLD_MS = 600;
  const FADE_IN_MS = 220;
  const FADE_OUT_MS = 520;
  const ATTACK_MS = 60;
  const RELEASE_MS = 240;
  const MAX_SEGMENTS = 64;

  const CORE_RGB = [238, 248, 255];
  const GLOW_RGB = [146, 228, 238];

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));

  function hash01(a, b) {
    let h = (Math.imul(a ^ 0x9e3779b9, 0x85ebca6b) ^ Math.imul((b + 0x632be5ab) | 0, 0xc2b2ae35)) >>> 0;
    h ^= h >>> 16;
    h = Math.imul(h, 0x7feb352d) >>> 0;
    h ^= h >>> 15;
    h = Math.imul(h, 0x846ca68b) >>> 0;
    h ^= h >>> 16;
    return (h >>> 0) / 4294967296;
  }

  function createConstellation(canvas, catalog) {
    const ctx = canvas.getContext('2d');
    let dpr = 1;
    let width = 1;
    let height = 1;
    let cover = {offsetX: 0, offsetY: 0, drawW: 1, drawH: 1};
    let avoid = null;
    let count = 0;
    let segments = [];
    let nodes = new Int16Array(1).fill(-1);
    let dirty = false;
    let framesDrawn = 0;
    let drawnSegments = 0;
    let globalPulse = 0;
    let smoothEnergy = 0;

    const sprite = document.createElement('canvas');
    const SPRITE = 48;
    sprite.width = SPRITE;
    sprite.height = SPRITE;
    {
      const s = sprite.getContext('2d');
      const c = SPRITE * 0.5;
      const halo = s.createRadialGradient(c, c, 0, c, c, c);
      halo.addColorStop(0, `rgba(${CORE_RGB[0]},${CORE_RGB[1]},${CORE_RGB[2]},0.95)`);
      halo.addColorStop(0.12, `rgba(${CORE_RGB[0]},${CORE_RGB[1]},${CORE_RGB[2]},0.75)`);
      halo.addColorStop(0.32, `rgba(${GLOW_RGB[0]},${GLOW_RGB[1]},${GLOW_RGB[2]},0.22)`);
      halo.addColorStop(1, `rgba(${GLOW_RGB[0]},${GLOW_RGB[1]},${GLOW_RGB[2]},0)`);
      s.fillStyle = halo;
      s.fillRect(0, 0, SPRITE, SPRITE);
    }

    function newSegment() {
      return {display: 0, slow: 0, flash: 0, pulse: 0, state: 'idle', belowMs: 0, fade: 0, alpha: 0};
    }

    function configure(n) {
      const next = clamp(Math.round(n), 1, MAX_SEGMENTS);
      if (next === count) return;
      count = next;
      segments = Array.from({length: count}, newSegment);
      nodes = new Int16Array(count + 1).fill(-1);
      dirty = true;
    }

    function reset() {
      for (const seg of segments) Object.assign(seg, newSegment());
      nodes.fill(-1);
      globalPulse = 0;
      smoothEnergy = 0;
      dirty = true;
    }

    function resize(maxDpr) {
      dpr = Math.min(window.devicePixelRatio || 1, maxDpr);
      width = Math.max(1, Math.round(window.innerWidth * dpr));
      height = Math.max(1, Math.round(window.innerHeight * dpr));
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
      }
      const scale = Math.max(width / SRC_W, height / SRC_H);
      const drawW = SRC_W * scale;
      const drawH = SRC_H * scale;
      cover = {offsetX: (width - drawW) * 0.5, offsetY: (height - drawH) * 0.5, drawW, drawH};
      dirty = true;
    }

    function setAvoidRect(rect) {
      avoid = rect
        ? {x0: rect.left * dpr, y0: rect.top * dpr, x1: (rect.left + rect.width) * dpr, y1: (rect.top + rect.height) * dpr}
        : null;
    }

    function boundaryX(k) {
      return X_MIN + (X_MAX - X_MIN) * (k / count);
    }

    function pickStar(k, stampMs, anchor) {
      const bx = boundaryX(k);
      const taken = new Set();
      for (let j = 0; j < nodes.length; j++) {
        if (j !== k && nodes[j] >= 0) taken.add(nodes[j]);
      }
      let half = 0.75 * (X_MAX - X_MIN) / count;
      let candidates = [];
      for (let attempt = 0; attempt < 8; attempt++) {
        candidates = [];
        for (let i = 0; i < catalog.length; i++) {
          if (taken.has(i)) continue;
          if (Math.abs(catalog[i].nx - bx) <= half) candidates.push(i);
        }
        if (candidates.length >= 2 || half > 1) break;
        half *= 1.7;
      }
      if (!candidates.length) {
        let best = -1;
        let bestDist = Infinity;
        for (let i = 0; i < catalog.length; i++) {
          const d = Math.abs(catalog[i].nx - bx);
          if (d < bestDist) {
            bestDist = d;
            best = i;
          }
        }
        return best;
      }
      const r = hash01(k * 977 + count * 131, stampMs);
      if (anchor >= 0 && candidates.length > 3) {
        const ay = catalog[anchor].ny;
        candidates.sort((a, b) => Math.abs(catalog[a].ny - ay) - Math.abs(catalog[b].ny - ay));
        candidates = candidates.slice(0, 3);
      }
      return candidates[Math.min(candidates.length - 1, Math.floor(r * candidates.length))];
    }

    function update(timestampSec, dtMs, levels, rhythm = {}) {
      const stampMs = Math.round(timestampSec * 1000);
      const attack = 1 - Math.exp(-dtMs / ATTACK_MS);
      const release = 1 - Math.exp(-dtMs / RELEASE_MS);
      const slowRate = 1 - Math.exp(-dtMs / 420);
      const flashDecay = Math.exp(-dtMs / 280);
      let moving = false;

      const beat = clamp(Number(rhythm.beat) || 0, 0, 1);
      const onset = clamp(Number(rhythm.onset) || 0, 0, 1);
      const energy = clamp(Number(rhythm.energy) || 0, 0, 1);
      smoothEnergy += (energy - smoothEnergy) * (1 - Math.exp(-dtMs / (energy > smoothEnergy ? 90 : 360)));
      const impulse = clamp(Math.max(beat, onset * 0.92, Math.max(0, energy - smoothEnergy) * 2.4), 0, 1);
      globalPulse = Math.max(impulse, globalPulse * Math.exp(-dtMs / 320));

      for (let i = 0; i < count; i++) {
        const seg = segments[i];
        const target = clamp(Number(levels[i]) || 0, 0, 1);
        seg.display += (target - seg.display) * (target > seg.display ? attack : release);
        if (seg.display < 0.0005 && target === 0) seg.display = 0;
        const level = seg.display;
        seg.slow += (level - seg.slow) * slowRate;
        seg.flash = Math.max(clamp((level - seg.slow) * 3.2, 0, 1), seg.flash * flashDecay);

        if (seg.state === 'idle') {
          if (level >= ON_LEVEL) {
            if (nodes[i] < 0) nodes[i] = pickStar(i, stampMs, nodes[i + 1]);
            if (nodes[i + 1] < 0) nodes[i + 1] = pickStar(i + 1, stampMs, nodes[i]);
            seg.state = 'active';
            seg.belowMs = 0;
          }
        } else if (seg.state === 'active') {
          if (level < OFF_LEVEL) {
            seg.belowMs += dtMs;
            if (seg.belowMs >= OFF_HOLD_MS) seg.state = 'fading';
          } else {
            seg.belowMs = 0;
          }
        } else if (seg.state === 'fading' && level >= ON_LEVEL) {
          seg.state = 'active';
          seg.belowMs = 0;
        }

        if (seg.state === 'active') {
          seg.fade = Math.min(1, seg.fade + dtMs / FADE_IN_MS);
        } else if (seg.state === 'fading') {
          seg.fade = Math.max(0, seg.fade - dtMs / FADE_OUT_MS);
          if (seg.fade <= 0) seg.state = 'idle';
        }

        const strength = clamp(level * 1.15, 0, 1);
        seg.pulse = clamp(Math.max(seg.flash, globalPulse * (0.35 + 0.65 * strength)), 0, 1);
        seg.alpha = seg.state === 'idle' ? 0 : clamp(seg.fade * (0.07 + 0.93 * strength) * (0.8 + 0.45 * seg.pulse), 0, 1);
        if (seg.state !== 'idle' || level > 0) moving = true;
      }

      for (let k = 0; k <= count; k++) {
        const used = (k > 0 && segments[k - 1].state !== 'idle') || (k < count && segments[k].state !== 'idle');
        if (!used) nodes[k] = -1;
      }
      return moving;
    }

    function starPoint(index) {
      const star = catalog[index];
      return [cover.offsetX + star.nx * cover.drawW, cover.offsetY + star.ny * cover.drawH];
    }

    function avoidFactor(ax, ay, bx, by) {
      if (!avoid) return 1;
      const pad = 18 * dpr;
      let worst = 0;
      for (let s = 0; s <= 4; s++) {
        const t = s / 4;
        const x = ax + (bx - ax) * t;
        const y = ay + (by - ay) * t;
        const dx = Math.min(x - avoid.x0, avoid.x1 - x);
        const dy = Math.min(y - avoid.y0, avoid.y1 - y);
        const inside = clamp(Math.min(dx, dy) / pad, 0, 1);
        worst = Math.max(worst, inside);
      }
      return 1 - 0.68 * worst;
    }

    function strokeSegment(ax, ay, bx, by) {
      ctx.beginPath();
      ctx.moveTo(ax, ay);
      ctx.lineTo(bx, by);
      ctx.stroke();
    }

    function draw(glowStrength) {
      ctx.clearRect(0, 0, width, height);
      dirty = false;
      drawnSegments = 0;
      if (!count) return;

      const glow = clamp(glowStrength, 0, 1.5);
      const lines = [];
      const nodeAlpha = new Float32Array(count + 1);
      const nodePulse = new Float32Array(count + 1);
      for (let i = 0; i < count; i++) {
        const seg = segments[i];
        if (seg.alpha <= 0.004 || nodes[i] < 0 || nodes[i + 1] < 0) continue;
        const [ax, ay] = starPoint(nodes[i]);
        const [bx, by] = starPoint(nodes[i + 1]);
        const alpha = seg.alpha * avoidFactor(ax, ay, bx, by);
        const pulse = seg.pulse;
        lines.push([ax, ay, bx, by, alpha, pulse]);
        nodeAlpha[i] = Math.max(nodeAlpha[i], alpha);
        nodeAlpha[i + 1] = Math.max(nodeAlpha[i + 1], alpha);
        nodePulse[i] = Math.max(nodePulse[i], pulse);
        nodePulse[i + 1] = Math.max(nodePulse[i + 1], pulse);
      }
      if (!lines.length) return;

      ctx.save();
      ctx.globalCompositeOperation = 'lighter';
      ctx.lineCap = 'round';

      if (glow > 0.01) {
        for (const [ax, ay, bx, by, alpha, pulse] of lines) {
          ctx.lineWidth = (6 + 10 * pulse) * dpr;
          ctx.strokeStyle = `rgba(${GLOW_RGB[0]},${GLOW_RGB[1]},${GLOW_RGB[2]},${clamp(alpha * (0.06 + 0.14 * pulse) * glow, 0, 1).toFixed(4)})`;
          strokeSegment(ax, ay, bx, by);
        }
        for (const [ax, ay, bx, by, alpha, pulse] of lines) {
          ctx.lineWidth = (2.6 + 3 * pulse) * dpr;
          ctx.strokeStyle = `rgba(${GLOW_RGB[0]},${GLOW_RGB[1]},${GLOW_RGB[2]},${clamp(alpha * (0.16 + 0.3 * pulse) * glow, 0, 1).toFixed(4)})`;
          strokeSegment(ax, ay, bx, by);
        }
        ctx.lineWidth = 1.3 * dpr;
        for (const [ax, ay, bx, by, alpha, pulse] of lines) {
          ctx.strokeStyle = `rgba(206,242,250,${clamp(alpha * (0.3 + 0.35 * pulse) * glow, 0, 1).toFixed(4)})`;
          strokeSegment(ax, ay, bx, by);
        }
      }

      ctx.lineWidth = Math.max(0.8, 0.7 * dpr);
      for (const [ax, ay, bx, by, alpha] of lines) {
        ctx.strokeStyle = `rgba(${CORE_RGB[0]},${CORE_RGB[1]},${CORE_RGB[2]},${clamp(alpha * 0.95, 0, 1).toFixed(4)})`;
        strokeSegment(ax, ay, bx, by);
      }

      for (let k = 0; k <= count; k++) {
        const a = nodeAlpha[k];
        if (a <= 0.004 || nodes[k] < 0) continue;
        const [x, y] = starPoint(nodes[k]);
        const p = nodePulse[k];
        const size = (10 + 6 * a) * (1 + 0.9 * p) * dpr;
        ctx.globalAlpha = clamp(a * (1 + 0.6 * p), 0, 1);
        ctx.drawImage(sprite, x - size * 0.5, y - size * 0.5, size, size);
      }
      ctx.restore();

      drawnSegments = lines.length;
      framesDrawn++;
    }

    function clear() {
      if (!dirty && !drawnSegments) return;
      ctx.clearRect(0, 0, width, height);
      drawnSegments = 0;
      dirty = false;
    }

    function isActive() {
      return segments.some(seg => seg.state !== 'idle' || seg.display > 0) || drawnSegments > 0;
    }

    function state() {
      const active = segments.filter(seg => seg.state === 'active').length;
      const fading = segments.filter(seg => seg.state === 'fading').length;
      return {
        segments: count,
        active,
        fading,
        drawnSegments,
        framesDrawn,
        globalPulse: Number(globalPulse.toFixed(3)),
        maxPulse: Number(Math.max(0, ...segments.map(seg => seg.pulse)).toFixed(3)),
        nodes: Array.from(nodes)
      };
    }

    return Object.freeze({configure, reset, resize, setAvoidRect, update, draw, clear, isActive, state});
  }

  window.museAuroraConstellation = Object.freeze({createConstellation});
})();
