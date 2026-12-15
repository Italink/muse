(() => {
  'use strict';

  const bridge = window.muse ?? window.chrome?.webview;
  const query = new URLSearchParams(location.search);
  const preview = !bridge;
  const root = document.documentElement;
  const canvas = document.querySelector('#clock-canvas');
  const ctx = canvas.getContext('2d', {alpha: true});
  const settings = {...window.museWidgetDefaults};

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
  const hexToRgb = hex => {
    const clean = String(hex || '#F5F9FF').replace('#', '');
    const n = parseInt(clean, 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  };
  const rgba = (rgb, a) => `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(a, 0, 1).toFixed(4)})`;

  const ZH_DAYS = ['星期日', '星期一', '星期二', '星期三', '星期四', '星期五', '星期六'];
  const EN_DAYS = ['SUN', 'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT'];
  const EN_MONTHS = ['JAN', 'FEB', 'MAR', 'APR', 'MAY', 'JUN', 'JUL', 'AUG', 'SEP', 'OCT', 'NOV', 'DEC'];

  let width = 0;
  let height = 0;
  let ratio = 1;
  let renderPadding = 0;
  let fontReady = false;
  let audioEnergy = 0;
  let smoothEnergy = 0;
  let beatPulse = 0;
  let lastAudioAt = -Infinity;
  let audioPendingStamp = false;
  let clockTime = 0;
  let lastPaintKey = '';
  let dirty = true;
  let rafId = 0;
  let previewLastTime = null;
  let offlineQueue = Promise.resolve();
  let offlineAnchorMs = null;

  if (preview) root.dataset.preview = '';
  if (document.fonts && document.fonts.ready) {
    document.fonts.ready.then(() => {
      fontReady = true;
      dirty = true;
      invalidate();
    });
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

  function formatClock(dateObj) {
    const rawH = dateObj.getHours();
    const h = settings.use24Hour ? rawH : (rawH % 12 || 12);
    const m = dateObj.getMinutes();
    const s = dateObj.getSeconds();
    const pad = n => String(n).padStart(2, '0');
    const timeStr = settings.showSeconds ? `${pad(h)}:${pad(m)}:${pad(s)}` : `${pad(h)}:${pad(m)}`;
    const ampm = settings.use24Hour ? '' : (rawH >= 12 ? 'PM' : 'AM');

    const yyyy = dateObj.getFullYear();
    const mm = dateObj.getMonth() + 1;
    const dd = dateObj.getDate();
    const wd = dateObj.getDay();
    let dateStr = '';
    if (settings.showDate) {
      if (settings.dateFormat === 'iso-week') {
        dateStr = `${yyyy}.${pad(mm)}.${pad(dd)}  ·  ${EN_DAYS[wd]}`;
      } else if (settings.dateFormat === 'short') {
        dateStr = `${EN_MONTHS[mm - 1]} ${pad(dd)}  ·  ${EN_DAYS[wd]}`;
      } else {
        dateStr = `${mm}月${dd}日  ·  ${ZH_DAYS[wd]}`;
      }
    }
    return {timeStr, ampm, dateStr};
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

  function paint(dateObj) {
    const pxW = canvas.width;
    const pxH = canvas.height;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, pxW, pxH);
    if (pxW < 2 || pxH < 2) return;

    const pad = renderPadding * ratio;
    const cw = Math.max(2, pxW - pad * 2);
    const ch = Math.max(2, pxH - pad * 2);
    const ox = pad;
    const oy = pad;

    const alpha = clamp(settings.opacity / 100, 0.1, 1);
    const textRgb = hexToRgb(settings.textColor);
    const accRgb = hexToRgb(settings.accentColor);
    const breath = settings.audioBreath ? clamp(smoothEnergy * 0.75 + beatPulse * 0.45, 0, 1) : 0;
    const {timeStr, ampm, dateStr} = formatClock(dateObj);

    ctx.save();
    ctx.globalAlpha = alpha;

    // Optional frosted glass capsule card for glass-pill style
    if (settings.clockStyle === 'glass-pill') {
      const m = Math.round(6 * ratio);
      const gx = ox + m;
      const gy = oy + m;
      const gw = Math.max(10, cw - m * 2);
      const gh = Math.max(10, ch - m * 2);
      const rad = Math.min(26 * ratio, gh * 0.46);

      const bgGrad = ctx.createLinearGradient(gx, gy, gx, gy + gh);
      bgGrad.addColorStop(0, `rgba(18, 28, 44, ${(0.56 + breath * 0.08).toFixed(3)})`);
      bgGrad.addColorStop(1, `rgba(10, 18, 30, ${(0.72 + breath * 0.06).toFixed(3)})`);
      drawRoundedRect(gx, gy, gw, gh, rad);
      ctx.fillStyle = bgGrad;
      ctx.fill();

      // Subtle inner accent glow driven by audio
      if (breath > 0.02) {
        const rg = ctx.createRadialGradient(gx + gw * 0.5, gy + gh * 0.15, 0, gx + gw * 0.5, gy + gh * 0.5, gw * 0.65);
        rg.addColorStop(0, rgba(accRgb, breath * 0.22));
        rg.addColorStop(1, rgba(accRgb, 0));
        ctx.fillStyle = rg;
        ctx.fill();
      }

      const borderGrad = ctx.createLinearGradient(gx, gy, gx + gw, gy + gh);
      borderGrad.addColorStop(0, `rgba(255,255,255,${(0.28 + breath * 0.16).toFixed(3)})`);
      borderGrad.addColorStop(0.5, rgba(accRgb, 0.24 + breath * 0.25));
      borderGrad.addColorStop(1, 'rgba(255,255,255,0.12)');
      ctx.strokeStyle = borderGrad;
      ctx.lineWidth = Math.max(1, 1.15 * ratio);
      ctx.stroke();
    }

    const isMetal = settings.clockStyle === 'poster-metal';
    const fontFamily = isMetal
      ? '"MuseBebas", "Segoe UI", sans-serif'
      : settings.fontStyle === 'thin-serif'
        ? '"Songti SC", "STSong", "Noto Serif CJK SC", "SimSun", Georgia, serif'
        : '"Segoe UI Light", "Helvetica Neue", "PingFang SC", "Microsoft YaHei UI", sans-serif';
    const fontWeight = isMetal ? '400' : (settings.fontStyle === 'thin-serif' ? '300' : '200');

    const baseScale = clamp(Math.min(cw / (310 * ratio), ch / (132 * ratio)), 0.52, 2.2) * settings.scale;
    const digitsFactor = settings.showSeconds ? 0.78 : 1.0;
    const timeSize = Math.round((isMetal ? 78 : 66) * baseScale * digitsFactor * ratio);
    const dateSize = Math.round((isMetal ? 13 : 14) * baseScale * ratio);

    const alignX = settings.align === 'left'
      ? ox + Math.round(24 * ratio)
      : settings.align === 'right'
        ? ox + cw - Math.round(24 * ratio)
        : ox + cw * 0.5;
    ctx.textAlign = settings.align;
    ctx.textBaseline = 'middle';

    const hasDate = Boolean(dateStr);
    const timeY = oy + ch * (hasDate ? 0.43 : 0.52);
    const dateY = timeY + timeSize * (isMetal ? 0.52 : 0.58);

    // Subtle ambient breathing halo behind numerals
    if (breath > 0.02 || settings.clockStyle === 'sunlit') {
      const glowR = Math.max(cw * 0.34, timeSize * 1.4);
      const rg = ctx.createRadialGradient(alignX, timeY, 0, alignX, timeY, glowR);
      rg.addColorStop(0, rgba(accRgb, 0.06 + breath * 0.24));
      rg.addColorStop(1, rgba(accRgb, 0));
      ctx.fillStyle = rg;
      ctx.beginPath();
      ctx.arc(alignX, timeY, glowR, 0, Math.PI * 2);
      ctx.fill();
    }

    ctx.font = `${fontWeight} ${timeSize}px ${fontFamily}`;
    if (isMetal) {
      // Metallic brushed vertical gradient (adapted from itachi poster clock)
      const grad = ctx.createLinearGradient(0, timeY - timeSize * 0.48, 0, timeY + timeSize * 0.48);
      grad.addColorStop(0, '#FFFFFF');
      grad.addColorStop(0.28, '#E4ECF5');
      grad.addColorStop(0.52, '#AEB9C9');
      grad.addColorStop(0.76, '#E8EEF5');
      grad.addColorStop(1, '#8A96A8');
      ctx.shadowColor = rgba(accRgb, 0.22 + breath * 0.38);
      ctx.shadowBlur = (14 + breath * 18) * ratio;
      ctx.shadowOffsetY = 2 * ratio;
      ctx.fillStyle = grad;
      ctx.fillText(timeStr, alignX, timeY);
      ctx.shadowBlur = 0;
      ctx.shadowOffsetY = 0;
      ctx.strokeStyle = 'rgba(255,255,255,0.22)';
      ctx.lineWidth = 0.75 * ratio;
      ctx.strokeText(timeStr, alignX, timeY);
    } else {
      ctx.shadowColor = `rgba(0, 12, 28, 0.42)`;
      ctx.shadowBlur = (12 + breath * 12) * ratio;
      ctx.shadowOffsetY = 2 * ratio;
      ctx.fillStyle = rgba(textRgb, 0.96);
      ctx.fillText(timeStr, alignX, timeY);
      if (breath > 0.04) {
        ctx.shadowColor = rgba(accRgb, breath * 0.55);
        ctx.shadowBlur = (18 + breath * 16) * ratio;
        ctx.shadowOffsetY = 0;
        ctx.fillText(timeStr, alignX, timeY);
      }
      ctx.shadowBlur = 0;
      ctx.shadowOffsetY = 0;
    }

    if (ampm) {
      const mW = ctx.measureText(timeStr).width;
      const amSize = Math.round(timeSize * 0.23);
      ctx.font = `500 ${amSize}px "Segoe UI", sans-serif`;
      ctx.fillStyle = rgba(accRgb, 0.85);
      const amX = settings.align === 'center'
        ? alignX + mW * 0.5 + 8 * ratio
        : settings.align === 'left'
          ? alignX + mW + 8 * ratio
          : alignX - mW - 8 * ratio;
      ctx.textAlign = settings.align === 'right' ? 'right' : 'left';
      ctx.fillText(ampm, amX, timeY - timeSize * 0.16);
      ctx.textAlign = settings.align;
    }

    if (hasDate) {
      // Hairline divider for poster-metal
      if (isMetal) {
        const lineW = Math.min(cw * 0.58, 170 * baseScale * ratio);
        const lx = settings.align === 'left' ? alignX : settings.align === 'right' ? alignX - lineW : alignX - lineW * 0.5;
        const lGrad = ctx.createLinearGradient(lx, 0, lx + lineW, 0);
        lGrad.addColorStop(0, rgba(accRgb, 0));
        lGrad.addColorStop(0.5, rgba(accRgb, 0.65 + breath * 0.35));
        lGrad.addColorStop(1, rgba(accRgb, 0));
        ctx.fillStyle = lGrad;
        ctx.fillRect(lx, dateY - dateSize * 1.05, lineW, Math.max(1, 1.0 * ratio));
      }
      ctx.font = `400 ${dateSize}px ${isMetal ? '"Segoe UI", "Microsoft YaHei UI", sans-serif' : fontFamily}`;
      ctx.shadowColor = 'rgba(0, 10, 24, 0.52)';
      ctx.shadowBlur = 8 * ratio;
      ctx.shadowOffsetY = 1 * ratio;
      ctx.fillStyle = rgba(textRgb, 0.78);
      ctx.fillText(dateStr, alignX, dateY);
    }

    ctx.restore();
  }

  function step(timestamp, delta, mode = 'realtime', warmup = false) {
    const offline = mode === 'offline';
    clockTime = timestamp;
    if (audioPendingStamp) {
      lastAudioAt = timestamp;
      audioPendingStamp = false;
    }
    const dtSec = clamp(Number(delta) || 0, 0, 0.2);
    if (preview) {
      audioEnergy = 0.25 + 0.25 * Math.sin(timestamp * 2.1);
      beatPulse = Math.pow(Math.max(0, Math.sin(timestamp * 2.4)), 8) * 0.65;
    } else if (!offline && timestamp - lastAudioAt >= 0.55) {
      audioEnergy = 0;
    }

    const rate = audioEnergy > smoothEnergy ? 12 : 4.5;
    smoothEnergy += (audioEnergy - smoothEnergy) * Math.min(1, dtSec * rate);
    if (!preview) beatPulse *= Math.exp(-dtSec / 0.18);

    let nowDate;
    if (offline) {
      if (offlineAnchorMs === null) offlineAnchorMs = Date.UTC(2026, 5, 21, 12, 0, 0);
      nowDate = new Date(offlineAnchorMs + Math.round(timestamp * 1000));
    } else {
      nowDate = new Date();
    }

    const secBucket = settings.showSeconds ? nowDate.getSeconds() : nowDate.getMinutes();
    const breathBucket = settings.audioBreath ? Math.round((smoothEnergy + beatPulse) * 40) : 0;
    const key = `${nowDate.getFullYear()}-${nowDate.getMonth()}-${nowDate.getDate()}-${nowDate.getHours()}-${nowDate.getMinutes()}-${secBucket}-${breathBucket}-${fontReady}`;
    if (!warmup && (dirty || key !== lastPaintKey)) {
      dirty = false;
      lastPaintKey = key;
      paint(nowDate);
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
