(() => {
  'use strict';

  const bridge = window.muse ?? window.chrome?.webview;
  const query = new URLSearchParams(location.search);
  const preview = !bridge;
  const root = document.documentElement;
  const canvas = document.querySelector('#media-canvas');
  const ctx = canvas.getContext('2d', {alpha: true});
  const settings = {...window.museWidgetDefaults};

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
  const hexToRgb = hex => {
    const clean = String(hex || '#7CE8F5').replace('#', '');
    const n = parseInt(clean, 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  };
  const rgba = (rgb, a) => `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(a, 0, 1).toFixed(4)})`;
  const hash = n => {
    const s = Math.sin(n * 127.1 + 311.7) * 43758.5453;
    return s - Math.floor(s);
  };

  const PREVIEW_LRC = `[00:00.00]海风拂过盛夏晴空，把旋律揉进云端
[00:04.20]星光沿着频率起伏，在桌面上轻轻呼吸
[00:08.50]此刻正在聆听的每一帧，都随节奏亮起
[00:13.00]让声音成为桌面的风景`;

  function parseLrc(text) {
    if (!text || typeof text !== 'string') return [];
    const lines = [];
    const re = /\[(\d{1,2}):(\d{2})(?:\.(\d{1,3}))?\]/g;
    for (const rawLine of text.split(/\r?\n/)) {
      const times = [];
      let m;
      re.lastIndex = 0;
      while ((m = re.exec(rawLine)) !== null) {
        const min = Number(m[1]);
        const sec = Number(m[2]);
        const frac = m[3] ? Number(m[3].padEnd(3, '0')) / 1000 : 0;
        times.push(min * 60 + sec + frac);
      }
      const content = rawLine.replace(re, '').trim();
      if (!content || !times.length) continue;
      for (const t of times) lines.push({time: t, text: content});
    }
    lines.sort((a, b) => a.time - b.time);
    return lines;
  }

  function formatTime(sec) {
    if (!Number.isFinite(sec) || sec < 0) return '0:00';
    const whole = Math.floor(sec);
    return `${Math.floor(whole / 60)}:${String(whole % 60).padStart(2, '0')}`;
  }

  let width = 0;
  let height = 0;
  let ratio = 1;
  let renderPadding = 0;
  let dirty = true;
  let rafId = 0;
  let previewLastTime = null;
  let offlineQueue = Promise.resolve();
  let clockTime = 0;

  let mediaTitle = '';
  let mediaArtist = '';
  let mediaAlbum = '';
  let mediaCoverSrc = '';
  let coverImg = null;
  let coverLoaded = false;
  let parsedLyrics = [];

  let posBase = 0;
  let posClockAnchor = 0;
  let posDuration = 0;
  let posPlaying = false;
  let posRate = 1;
  let posAnchorPending = false;

  let activeLyricIndex = -1;
  let currentLine = '';
  let nextLine = '';
  let enterProgress = 1;
  let visibilityAlpha = 1;
  let audioEnergy = 0;
  let smoothEnergy = 0;
  let beatPulse = 0;
  let lastAudioAt = -Infinity;
  let audioPendingStamp = false;
  let particleSeed = 1;
  const particles = [];

  if (preview) {
    root.dataset.preview = '';
    mediaTitle = 'Sea Breeze';
    mediaArtist = 'Roa';
    mediaAlbum = 'Summer Breeze';
    parsedLyrics = parseLrc(PREVIEW_LRC);
    posDuration = 160;
    posPlaying = true;
  }

  function invalidate() {
    if (bridge) {
      bridge.postMessage({type: 'frameClock', version: 1, idle: false});
      return;
    }
    if (!rafId && !document.hidden) rafId = requestAnimationFrame(previewTick);
  }

  function resize() {
    const rect = canvas.getBoundingClientRect();
    const nextRatio = Math.min(window.devicePixelRatio || 1, 2);
    if (width !== rect.width || height !== rect.height || ratio !== nextRatio) {
      width = rect.width;
      height = rect.height;
      ratio = nextRatio;
      canvas.width = Math.max(1, Math.round(width * ratio));
      canvas.height = Math.max(1, Math.round(height * ratio));
      dirty = true;
      invalidate();
    }
  }

  function applySettings(values) {
    for (const item of window.museWidgetSchema) {
      const val = values[item.key];
      if (item.type === 'number' && Number.isFinite(val)) settings[item.key] = clamp(val, item.min, item.max);
      else if (item.type === 'boolean' && typeof val === 'boolean') settings[item.key] = val;
      else if (item.type === 'color' && /^#[a-f0-9]{6}$/i.test(val)) settings[item.key] = val;
      else if (item.type === 'select' && item.options.some(o => o.value === val)) settings[item.key] = val;
    }
    root.style.setProperty('--preview-width', `${settings.windowWidth}px`);
    root.style.setProperty('--preview-height', `${settings.windowHeight}px`);
    resize();
    dirty = true;
    invalidate();
  }

  function loadCover(src) {
    if (src === mediaCoverSrc) return;
    mediaCoverSrc = src || '';
    coverLoaded = false;
    coverImg = null;
    if (!mediaCoverSrc) {
      dirty = true;
      invalidate();
      return;
    }
    const img = new Image();
    img.onload = () => {
      if (mediaCoverSrc === src) {
        coverImg = img;
        coverLoaded = true;
        dirty = true;
        invalidate();
      }
    };
    img.onerror = () => {
      if (mediaCoverSrc === src) {
        coverImg = null;
        coverLoaded = false;
        dirty = true;
        invalidate();
      }
    };
    img.src = mediaCoverSrc;
  }

  function spawnDissolveParticles(oldText, effect) {
    if (!oldText || effect === 'fade') return;
    const count = Math.min(48, Math.max(18, oldText.length * 3));
    const accRgb = hexToRgb(settings.accentColor);
    for (let i = 0; i < count; i++) {
      particleSeed++;
      const r1 = hash(particleSeed * 3.17);
      const r2 = hash(particleSeed * 7.91);
      const r3 = hash(particleSeed * 13.3);
      let vx = (r1 - 0.5) * 44;
      let vy = -12 - r2 * 28;
      let color = [240, 248, 255];
      if (effect === 'sunwind') {
        vx = -22 - r1 * 56;
        vy = -8 - r2 * 22;
        color = r3 > 0.45 ? [255, 236, 178] : [255, 252, 240];
      } else if (effect === 'ember') {
        vx = (r1 - 0.35) * 38;
        vy = -18 - r2 * 38;
        color = r3 > 0.58 ? [220, 62, 74] : [220, 228, 238];
      } else {
        // stardust
        color = r3 > 0.5 ? accRgb : [245, 252, 255];
      }
      particles.push({
        u: 0.08 + (i / count) * 0.84 + (r1 - 0.5) * 0.06,
        yOff: (r2 - 0.5) * 14,
        vx,
        vy,
        size: 1.0 + r3 * 2.1,
        age: 0,
        life: 0.65 + r2 * 0.55,
        color,
        star: effect === 'stardust' && r3 > 0.65
      });
    }
    if (particles.length > 140) particles.splice(0, particles.length - 140);
  }

  function drawRoundedRect(x, y, w, h, r) {
    const rad = Math.min(r, w * 0.5, h * 0.5);
    ctx.beginPath();
    ctx.moveTo(x + rad, y);
    ctx.arcTo(x + w, y, x + w, y + h, rad);
    ctx.arcTo(x + w, y + h, x, y + h, rad);
    ctx.arcTo(x, y + h, x, y, rad);
    ctx.arcTo(x, y, x + w, y, rad);
    ctx.closePath();
  }

  function fitText(text, maxWidth) {
    if (!text) return '';
    if (ctx.measureText(text).width <= maxWidth) return text;
    let lo = 0;
    let hi = text.length;
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (ctx.measureText(text.slice(0, mid) + '…').width <= maxWidth) lo = mid;
      else hi = mid - 1;
    }
    return lo > 0 ? text.slice(0, lo) + '…' : '…';
  }

  function drawCoverArt(x, y, size, accRgb) {
    const rad = Math.round(size * 0.18);
    ctx.save();
    drawRoundedRect(x, y, size, size, rad);
    ctx.shadowColor = 'rgba(0, 6, 18, 0.45)';
    ctx.shadowBlur = 12 * ratio;
    ctx.shadowOffsetY = 3 * ratio;
    ctx.fillStyle = 'rgba(18, 28, 44, 0.88)';
    ctx.fill();
    ctx.shadowBlur = 0;
    ctx.shadowOffsetY = 0;

    ctx.clip();
    if (coverLoaded && coverImg) {
      const iw = coverImg.naturalWidth || 1;
      const ih = coverImg.naturalHeight || 1;
      const s = Math.max(size / iw, size / ih);
      const dw = iw * s;
      const dh = ih * s;
      ctx.drawImage(coverImg, x + (size - dw) * 0.5, y + (size - dh) * 0.5, dw, dh);
    } else {
      // Sleek vinyl disc fallback emblem
      const bg = ctx.createLinearGradient(x, y, x + size, y + size);
      bg.addColorStop(0, rgba(accRgb, 0.36));
      bg.addColorStop(1, 'rgba(12, 22, 36, 0.94)');
      ctx.fillStyle = bg;
      ctx.fillRect(x, y, size, size);
      const cx = x + size * 0.5;
      const cy = y + size * 0.5;
      ctx.strokeStyle = 'rgba(255,255,255,0.22)';
      ctx.lineWidth = Math.max(1, 1.1 * ratio);
      ctx.beginPath();
      ctx.arc(cx, cy, size * 0.31, 0, Math.PI * 2);
      ctx.stroke();
      ctx.fillStyle = rgba(accRgb, 0.85);
      ctx.beginPath();
      ctx.arc(cx, cy, size * 0.10, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();

    drawRoundedRect(x, y, size, size, rad);
    ctx.strokeStyle = 'rgba(255,255,255,0.22)';
    ctx.lineWidth = Math.max(1, 1 * ratio);
    ctx.stroke();
  }

  function paint(curPosSec) {
    const pxW = canvas.width;
    const pxH = canvas.height;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, pxW, pxH);
    if (pxW < 2 || pxH < 2 || visibilityAlpha <= 0.005) return;

    const pad = renderPadding * ratio;
    const ox = pad;
    const oy = pad;
    const cw = Math.max(2, pxW - pad * 2);
    const ch = Math.max(2, pxH - pad * 2);

    const alpha = clamp(settings.opacity / 100, 0.1, 1) * visibilityAlpha;
    const accRgb = hexToRgb(settings.accentColor);
    const fontFamily = settings.fontStyle === 'thin-serif'
      ? '"Songti SC", "STSong", "Noto Serif CJK SC", "SimSun", Georgia, serif'
      : '"Segoe UI", "PingFang SC", "Microsoft YaHei UI", sans-serif';
    const breath = clamp(smoothEnergy * 0.65 + beatPulse * 0.35, 0, 1);

    ctx.save();
    ctx.globalAlpha = alpha;

    const hasMedia = Boolean(mediaTitle || mediaArtist || currentLine);
    const titleText = mediaTitle || (hasMedia ? '' : '等待播放音乐');
    const artistText = mediaArtist || (hasMedia ? '' : 'SMTC / muse Web 同步就绪');
    const showLyricsBlock = settings.showLyrics && Boolean(currentLine);

    if (settings.cardStyle === 'lyrics-ribbon') {
      const cx = ox + cw * 0.5;
      const lyricSize = Math.round(clamp(ch * 0.22, 16 * ratio, 30 * ratio) * settings.lyricScale);
      const nextSize = Math.round(lyricSize * 0.68);
      const subSize = Math.round(clamp(ch * 0.10, 10 * ratio, 13 * ratio));
      const mainY = oy + ch * (nextLine ? 0.44 : 0.52);

      // Subtle track subtitle at top
      if (titleText) {
        const tag = artistText ? `${titleText}  ·  ${artistText}` : titleText;
        ctx.font = `400 ${subSize}px ${fontFamily}`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillStyle = 'rgba(220, 234, 248, 0.66)';
        ctx.shadowColor = 'rgba(0, 8, 22, 0.55)';
        ctx.shadowBlur = 8 * ratio;
        ctx.fillText(fitText(tag, cw * 0.90), cx, oy + ch * 0.17);
      }

      const mainText = showLyricsBlock ? currentLine : (titleText || '等待同步歌词');
      const slideY = (1 - enterProgress) * 8 * ratio;
      ctx.font = `500 ${lyricSize}px ${fontFamily}`;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.shadowColor = rgba(accRgb, 0.35 + breath * 0.40);
      ctx.shadowBlur = (14 + breath * 12) * ratio;
      ctx.fillStyle = `rgba(248, 252, 255, ${(0.96 * enterProgress).toFixed(3)})`;
      ctx.fillText(fitText(mainText, cw * 0.92), cx, mainY + slideY);

      if (showLyricsBlock && nextLine) {
        ctx.font = `400 ${nextSize}px ${fontFamily}`;
        ctx.shadowColor = 'rgba(0, 8, 22, 0.48)';
        ctx.shadowBlur = 8 * ratio;
        ctx.fillStyle = 'rgba(202, 220, 238, 0.52)';
        ctx.fillText(fitText(nextLine, cw * 0.88), cx, mainY + lyricSize * 1.18);
      }

      drawParticles(ox, cw, mainY, ratio, alpha);
      ctx.restore();
      return;
    }

    // Floating or glass-card layout
    const isCard = settings.cardStyle === 'glass-card';
    const inset = isCard ? Math.round(14 * ratio) : Math.round(8 * ratio);
    if (isCard) {
      const m = Math.round(4 * ratio);
      const gx = ox + m;
      const gy = oy + m;
      const gw = Math.max(12, cw - m * 2);
      const gh = Math.max(12, ch - m * 2);
      const rad = Math.min(20 * ratio, gh * 0.24);
      const bg = ctx.createLinearGradient(gx, gy, gx, gy + gh);
      bg.addColorStop(0, 'rgba(16, 26, 42, 0.68)');
      bg.addColorStop(1, 'rgba(9, 16, 28, 0.80)');
      drawRoundedRect(gx, gy, gw, gh, rad);
      ctx.fillStyle = bg;
      ctx.fill();
      if (breath > 0.02) {
        const glow = ctx.createRadialGradient(gx + gw * 0.2, gy + gh * 0.2, 0, gx + gw * 0.3, gy + gh * 0.5, gw * 0.7);
        glow.addColorStop(0, rgba(accRgb, breath * 0.20));
        glow.addColorStop(1, rgba(accRgb, 0));
        ctx.fillStyle = glow;
        ctx.fill();
      }
      ctx.strokeStyle = `rgba(255, 255, 255, ${(0.18 + breath * 0.14).toFixed(3)})`;
      ctx.lineWidth = Math.max(1, 1.1 * ratio);
      ctx.stroke();
    }

    const innerX = ox + inset;
    const innerY = oy + inset;
    const innerW = Math.max(20, cw - inset * 2);
    const innerH = Math.max(20, ch - inset * 2);

    const coverSize = settings.showCover ? Math.round(clamp(innerH * (showLyricsBlock ? 0.52 : 0.72), 40 * ratio, 76 * ratio)) : 0;
    const headerH = coverSize > 0 ? coverSize : Math.round(clamp(innerH * 0.42, 34 * ratio, 52 * ratio));
    const headerY = showLyricsBlock ? innerY : innerY + (innerH - headerH) * 0.5;

    if (coverSize > 0) {
      drawCoverArt(innerX, headerY, coverSize, accRgb);
    }

    const textX = innerX + (coverSize > 0 ? coverSize + Math.round(14 * ratio) : 0);
    const textW = Math.max(20, innerW - (textX - innerX));
    const titleSize = Math.round(clamp(headerH * 0.32, 13 * ratio, 20 * ratio));
    const artistSize = Math.round(clamp(headerH * 0.22, 10.5 * ratio, 14 * ratio));

    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    ctx.shadowColor = 'rgba(0, 8, 22, 0.58)';
    ctx.shadowBlur = 10 * ratio;
    ctx.shadowOffsetY = 1.5 * ratio;

    ctx.font = `600 ${titleSize}px ${fontFamily}`;
    ctx.fillStyle = 'rgba(246, 251, 255, 0.96)';
    ctx.fillText(fitText(titleText, textW), textX, headerY + headerH * (settings.showProgress ? 0.26 : 0.36));

    if (artistText) {
      ctx.font = `400 ${artistSize}px ${fontFamily}`;
      ctx.fillStyle = 'rgba(196, 214, 234, 0.76)';
      ctx.fillText(fitText(artistText, textW), textX, headerY + headerH * (settings.showProgress ? 0.58 : 0.70));
    }

    // Progress bar inside header
    if (settings.showProgress && posDuration > 0) {
      const barY = headerY + headerH * 0.86;
      const barH = Math.max(2, Math.round(3 * ratio));
      const frac = clamp(curPosSec / posDuration, 0, 1);
      const timeLabel = `${formatTime(curPosSec)} / ${formatTime(posDuration)}`;
      const timeFontSize = Math.round(10 * ratio);
      ctx.font = `400 ${timeFontSize}px "Segoe UI", monospace`;
      const timeW = ctx.measureText(timeLabel).width + 8 * ratio;
      const barW = Math.max(24 * ratio, textW - timeW);

      ctx.shadowBlur = 0;
      ctx.shadowOffsetY = 0;
      drawRoundedRect(textX, barY - barH * 0.5, barW, barH, barH * 0.5);
      ctx.fillStyle = 'rgba(255, 255, 255, 0.16)';
      ctx.fill();

      const fillW = Math.max(barH, barW * frac);
      const pGrad = ctx.createLinearGradient(textX, 0, textX + barW, 0);
      pGrad.addColorStop(0, rgba(accRgb, 0.95));
      pGrad.addColorStop(1, 'rgba(240, 252, 255, 0.95)');
      drawRoundedRect(textX, barY - barH * 0.5, fillW, barH, barH * 0.5);
      ctx.fillStyle = pGrad;
      ctx.fill();

      ctx.textAlign = 'right';
      ctx.fillStyle = 'rgba(190, 210, 230, 0.72)';
      ctx.fillText(timeLabel, textX + textW, barY);
      ctx.textAlign = 'left';
    }

    // Synced lyrics section below header
    if (showLyricsBlock) {
      const lyricZoneTop = headerY + headerH + Math.round(10 * ratio);
      const lyricZoneH = Math.max(20 * ratio, innerY + innerH - lyricZoneTop);
      const lyricSize = Math.round(clamp(lyricZoneH * 0.42, 13 * ratio, 22 * ratio) * settings.lyricScale);
      const nextSize = Math.round(lyricSize * 0.76);
      const curY = lyricZoneTop + lyricZoneH * (nextLine ? 0.34 : 0.52);
      const slideY = (1 - enterProgress) * 6 * ratio;

      ctx.font = `500 ${lyricSize}px ${fontFamily}`;
      ctx.shadowColor = rgba(accRgb, 0.34 + breath * 0.36);
      ctx.shadowBlur = (12 + breath * 10) * ratio;
      ctx.shadowOffsetY = 1 * ratio;
      ctx.fillStyle = `rgba(248, 253, 255, ${(0.96 * enterProgress).toFixed(3)})`;
      ctx.fillText(fitText(currentLine, innerW), innerX, curY + slideY);

      if (nextLine) {
        ctx.font = `400 ${nextSize}px ${fontFamily}`;
        ctx.shadowColor = 'rgba(0, 8, 22, 0.48)';
        ctx.shadowBlur = 7 * ratio;
        ctx.fillStyle = 'rgba(192, 212, 232, 0.52)';
        ctx.fillText(fitText(nextLine, innerW), innerX, curY + lyricSize * 1.15);
      }

      drawParticles(innerX, innerW, curY, ratio, alpha);
    }

    ctx.restore();
  }

  function drawParticles(baseX, spanW, baseY, dpr, alpha) {
    if (!particles.length) return;
    ctx.shadowBlur = 0;
    ctx.shadowOffsetY = 0;
    for (const p of particles) {
      const prog = clamp(p.age / p.life, 0, 1);
      const fade = Math.sin(Math.min(1, prog * 4) * Math.PI * 0.5) * Math.pow(1 - prog, 1.45);
      if (fade <= 0.01) continue;
      const x = baseX + p.u * spanW + p.vx * p.age * dpr;
      const y = baseY + p.yOff * dpr + p.vy * p.age * dpr;
      const r = p.size * dpr * (1 - prog * 0.35);
      ctx.fillStyle = rgba(p.color, fade * alpha * 0.92);
      if (p.star) {
        const arm = r * 2.4;
        ctx.fillRect(x - arm, y - 0.5 * dpr, arm * 2, 1 * dpr);
        ctx.fillRect(x - 0.5 * dpr, y - arm, 1 * dpr, arm * 2);
      } else {
        ctx.beginPath();
        ctx.arc(x, y, r, 0, Math.PI * 2);
        ctx.fill();
      }
    }
  }

  function resolveLyricPosition(nowSec) {
    if (preview) return (nowSec % 18);
    if (!posPlaying) return posBase;
    const elapsed = Math.max(0, nowSec - posClockAnchor);
    const est = posBase + elapsed * posRate;
    return posDuration > 0 ? clamp(est, 0, posDuration) : est;
  }

  function step(timestamp, delta, mode = 'realtime', warmup = false) {
    const offline = mode === 'offline';
    clockTime = timestamp;
    if (posAnchorPending) {
      posClockAnchor = timestamp;
      posAnchorPending = false;
    }
    if (audioPendingStamp) {
      lastAudioAt = timestamp;
      audioPendingStamp = false;
    }
    const dtSec = clamp(Number(delta) || 0, 0, 0.2);

    if (preview) {
      audioEnergy = 0.28 + 0.22 * Math.sin(timestamp * 2.2);
      beatPulse = Math.pow(Math.max(0, Math.sin(timestamp * 2.5)), 8) * 0.6;
    } else if (!offline && timestamp - lastAudioAt >= 0.55) {
      audioEnergy = 0;
    }
    const rate = audioEnergy > smoothEnergy ? 12 : 4.5;
    smoothEnergy += (audioEnergy - smoothEnergy) * Math.min(1, dtSec * rate);
    if (!preview) beatPulse *= Math.exp(-dtSec / 0.18);

    const curPos = resolveLyricPosition(timestamp);
    const hasContent = Boolean(mediaTitle || mediaArtist || parsedLyrics.length > 0);
    const targetVis = (!hasContent && settings.hideWhenIdle && !preview) ? 0 : 1;
    if (Math.abs(visibilityAlpha - targetVis) > 0.002) {
      visibilityAlpha += (targetVis - visibilityAlpha) * Math.min(1, dtSec * 6.5);
      dirty = true;
    } else {
      visibilityAlpha = targetVis;
    }

    if (settings.showLyrics && parsedLyrics.length > 0) {
      const lyricTime = curPos + (settings.lyricsOffsetMs || 0) / 1000;
      let idx = -1;
      for (let i = 0; i < parsedLyrics.length; i++) {
        if (parsedLyrics[i].time <= lyricTime) idx = i;
        else break;
      }
      if (idx !== activeLyricIndex) {
        const prevText = currentLine;
        activeLyricIndex = idx;
        currentLine = idx >= 0 ? parsedLyrics[idx].text : '';
        nextLine = idx >= 0 && idx + 1 < parsedLyrics.length ? parsedLyrics[idx + 1].text : (idx === -1 && parsedLyrics.length ? parsedLyrics[0].text : '');
        enterProgress = 0;
        if (!warmup && prevText) spawnDissolveParticles(prevText, settings.lyricEffect);
        dirty = true;
      }
    } else if (currentLine || nextLine) {
      activeLyricIndex = -1;
      currentLine = '';
      nextLine = '';
      dirty = true;
    }

    if (enterProgress < 1) {
      enterProgress = Math.min(1, enterProgress + dtSec / 0.34);
      dirty = true;
    }

    for (let i = particles.length - 1; i >= 0; i--) {
      particles[i].age += dtSec;
      if (particles[i].age >= particles[i].life) particles.splice(i, 1);
      dirty = true;
    }

    if (posPlaying && posDuration > 0 && settings.showProgress) dirty = true;
    if (smoothEnergy > 0.01 || beatPulse > 0.01) dirty = true;

    if (!warmup && dirty) {
      dirty = false;
      paint(curPos);
    }

    if (preview) invalidate();
  }

  function previewTick(ms) {
    rafId = 0;
    const ts = ms / 1000;
    const dt = previewLastTime === null ? 1 / 60 : clamp(ts - previewLastTime, 0, 0.1);
    previewLastTime = ts;
    step(ts, dt, 'realtime');
  }

  function commitOfflineFrame() {
    if (document.hidden) return Promise.resolve();
    return new Promise(resolve => requestAnimationFrame(resolve));
  }

  new ResizeObserver(resize).observe(canvas);
  window.addEventListener('resize', resize);

  if (bridge) {
    bridge.addEventListener('message', ({data}) => {
      if (data?.version !== 1) return;
      if (data.type === 'viewport' && Number.isInteger(data.renderPadding) && data.renderPadding >= 0 && data.renderPadding <= 256) {
        if (renderPadding !== data.renderPadding) {
          renderPadding = data.renderPadding;
          dirty = true;
          invalidate();
        }
      } else if (data.type === 'settings' && data.values) {
        applySettings(data.values);
      } else if (data.type === 'media') {
        mediaTitle = String(data.title || '').trim();
        mediaArtist = String(data.artist || '').trim();
        mediaAlbum = String(data.album || '').trim();
        loadCover(String(data.cover || ''));
        parsedLyrics = parseLrc(data.lyrics || '');
        activeLyricIndex = -1;
        dirty = true;
        invalidate();
      } else if (data.type === 'mediaPosition') {
        posBase = Number(data.position) || 0;
        posDuration = Number(data.duration) || 0;
        posPlaying = Boolean(data.playing);
        posRate = Number(data.rate) || 1;
        posAnchorPending = true;
        dirty = true;
        invalidate();
      } else if (data.type === 'audio' && Array.isArray(data.bands)) {
        let sum = 0;
        for (let i = 0; i < data.bands.length; i++) sum += Number(data.bands[i]) || 0;
        audioEnergy = data.bands.length ? clamp((sum / data.bands.length) * 4.5, 0, 1) : 0;
        beatPulse = Math.max(beatPulse, clamp(Number(data.beatPulse) || 0, 0, 1));
        audioPendingStamp = true;
      } else if (data.type === 'frame' && Number.isFinite(data.timestamp) && Number.isFinite(data.delta)) {
        if (data.mode === 'offline') {
          const frameIndex = data.frameIndex;
          const ts = data.timestamp;
          const dt = data.delta;
          const warmup = Boolean(data.warmup);
          offlineQueue = offlineQueue.then(async () => {
            step(ts, dt, 'offline', warmup);
            if (!warmup) await commitOfflineFrame();
            if (Number.isInteger(frameIndex)) bridge.postMessage({type: 'frameDone', version: 1, frameIndex});
          });
        } else if (!document.hidden) {
          step(data.timestamp, data.delta, 'realtime');
        }
      }
    });
    bridge.postMessage({type: 'ready', version: 1, capabilities: {frameClock: true, parallelSlice: true}});
  } else {
    const values = {};
    for (const item of window.museWidgetSchema) {
      if (!query.has(item.key)) continue;
      const v = query.get(item.key);
      values[item.key] = item.type === 'number' ? Number(v) : item.type === 'boolean' ? v === 'true' || v === '1' : v;
    }
    applySettings(values);
  }
  applySettings({});
})();
