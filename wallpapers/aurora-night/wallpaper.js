(() => {
  'use strict';

  const SRC_W = 3328;
  const SRC_H = 1920;
  const RIBBON_POINTS = 72;
  const MAX_DPR = 1.5;

  const bridge = window.muse ?? window.chrome?.webview;
  const query = new URLSearchParams(location.search);
  const preview = !bridge;
  const previewSilent = query.get('silent') === '1';
  const previewEmpty = query.get('empty') === '1';
  const previewPaused = query.get('paused') === '1';
  const previewInstrumental = query.get('instrumental') === '1';
  const previewDissolveDemo = query.get('dissolveDemo') === '1';

  const sceneStage = document.querySelector('#scene-stage');
  const poster = document.querySelector('#poster');
  const video = document.querySelector('#bg-video');
  const bgCanvas = document.querySelector('#bg-canvas');
  const bgCtx = bgCanvas.getContext('2d', {alpha: false});
  const starCanvas = document.querySelector('#starfield');
  const constellationCanvas = document.querySelector('#constellation');
  const lyricFxCanvas = document.querySelector('#lyric-fx');
  const skyStage = document.querySelector('#sky-stage');
  const spectrumZone = document.querySelector('#spectrum-zone');
  const mediaZone = document.querySelector('#media-zone');
  const canvas = document.querySelector('#spectrum');
  const ctx = canvas.getContext('2d');

  const glowCanvas = document.createElement('canvas');
  const glowCtx = glowCanvas.getContext('2d');
  const BAR_ATLAS_H = 128;
  const PEAK_BUCKETS = 32;
  const PEAK_CELL = 48;
  const PEAK_BASE_ARM = 19;
  const barAtlas = document.createElement('canvas');
  const barAtlasCtx = barAtlas.getContext('2d');
  const peakStarAtlas = document.createElement('canvas');
  const peakStarAtlasCtx = peakStarAtlas.getContext('2d');
  let barAtlasKey = '';
  let peakAtlasKey = '';

  const settings = {...window.museAuroraSettings.defaults};
  const aurora = window.museNativeAurora.create(document.querySelector('#native-aurora'));
  const starfield = window.museAuroraStarfield.createStarfield(starCanvas);
  const constellation = window.museAuroraConstellation.createConstellation(constellationCanvas, starfield.catalog());
  const constellationLevels = new Float32Array(64);
  const ice = window.museCloudIce.create(document.querySelector('#cloud-ice'));
  const iceLevels = new Float32Array(256);
  const iceTails = new Float32Array(256);
  let iceGeometry;
  const dissolve = window.museAuroraDissolve.createDissolveEngine(lyricFxCanvas);
  let stageScale = 1;
  const media = window.museAuroraMedia.createController(settings, {
    onLineLeave(oldText, element) {
      if (!settings.lyricDissolve || (!inOfflineMode && document.hidden)) return false;
      const started = dissolve.spawn(oldText, element, stageScale);
      if (started && preview) schedulePreview();
      return started;
    }
  });

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
  const softCeiling = (value, knee = 0.68) => {
    if (value <= 0) return 0;
    if (value <= knee) return value;
    const head = 1 - knee;
    const over = (value - knee) / head;
    return knee + head * (over / (1 + over));
  };

  let barCount = settings.barCount;
  let heights = new Float64Array(barCount);
  let peaks = new Float64Array(barCount);
  let peakVel = new Float64Array(barCount);
  const previewBands = new Float32Array(256);

  let bands = preview && !previewSilent && !previewPaused ? previewBands : [];
  let streamId = null;
  let audioReceivedAt = -Infinity;
  let audioPendingStamp = false;
  let beatPulse = 0;
  let onsetPulse = 0;
  let clockTime = 0;
  let lastRealtimeFrame = -Infinity;
  let previewLastTime = null;
  let rafId = 0;
  let dpr = 1;
  let presence = 0;
  let videoPlayAttempt = false;
  let videoPlayAttemptAt = -1e5;
  let lastPlayTry = -1e5;
  let videoRetryGap = 0.8;
  let videoPauseTimer = 0;
  let inOfflineMode = false;
  let allowRealtimeVideo = true;
  let videoError = '';
  let offlineVideo = null;
  let offlineFrameIndex = -1;
  let offlineCanvasDirty = true;
  let offlineVideoSuspended = false;
  let bgCanvasReady = false;
  let framesDrawn = 0;
  let offlineQueue = Promise.resolve();
  let stageRect = {left: 0, top: 0, width: 0, height: 0, mode: 'landscape'};
  let anchorX = 0.5;
  let anchorY = 0.5;

  function nativeSpectrum() {
    return settings.showSpectrum && settings.spectrumStyle === 'native-aurora';
  }

  function hexToRgb(hex) {
    const clean = hex.replace('#', '');
    const value = parseInt(clean, 16);
    return [(value >> 16) & 255, (value >> 8) & 255, value & 255];
  }

  function mixRgb(a, b, t) {
    return [
      Math.round(a[0] + (b[0] - a[0]) * t),
      Math.round(a[1] + (b[1] - a[1]) * t),
      Math.round(a[2] + (b[2] - a[2]) * t)
    ];
  }

  function rgba(rgb, alpha) {
    return `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${clamp(alpha, 0, 1).toFixed(4)})`;
  }

  function sampleColor(u) {
    const mode = settings.spectrumColorMode;
    if (mode === 'silver') {
      const c0 = [194, 224, 255];
      const c1 = [245, 250, 255];
      const k = 1 - Math.abs(u * 2 - 1);
      return mixRgb(c0, c1, k * 0.75);
    }
    if (mode === 'custom') {
      const base = hexToRgb(settings.accentColor);
      const lift = mixRgb(base, [242, 250, 255], 0.32);
      const k = 1 - Math.abs(u * 2 - 1);
      return mixRgb(base, lift, k * 0.45);
    }
    // Aurora harmony matching the teal, ice-silver, violet, and faint rose veil in the video.
    const stops = [
      [112, 240, 212],
      [162, 242, 236],
      [232, 246, 255],
      [194, 168, 255],
      [230, 174, 226]
    ];
    const t = settings.spectrumMirror ? Math.abs(u * 2 - 1) : u;
    const scaled = clamp(t, 0, 1) * (stops.length - 1);
    const idx = Math.min(stops.length - 2, Math.floor(scaled));
    return mixRgb(stops[idx], stops[idx + 1], scaled - idx);
  }

  function ensureOfflineCanvasSize() {
    const bw = Math.max(1, Math.round(window.innerWidth * dpr));
    const bh = Math.max(1, Math.round(window.innerHeight * dpr));
    if (bgCanvas.width !== bw || bgCanvas.height !== bh) {
      bgCanvas.width = bw;
      bgCanvas.height = bh;
      offlineCanvasDirty = true;
    }
  }

  function drawOfflineVideoFrame(frame) {
    ensureOfflineCanvasSize();
    const cw = bgCanvas.width;
    const ch = bgCanvas.height;
    const fw = frame.displayWidth || frame.codedWidth || SRC_W;
    const fh = frame.displayHeight || frame.codedHeight || SRC_H;
    const srcAspect = fw / Math.max(1, fh);
    const dstAspect = cw / Math.max(1, ch);
    let sx = 0;
    let sy = 0;
    let sw = fw;
    let sh = fh;
    if (srcAspect > dstAspect) {
      sw = fh * dstAspect;
      sx = (fw - sw) * anchorX;
    } else if (srcAspect < dstAspect) {
      sh = fw / dstAspect;
      sy = (fh - sh) * anchorY;
    }
    bgCtx.drawImage(frame, sx, sy, sw, sh, 0, 0, cw, ch);
    offlineCanvasDirty = false;
  }

  function disposeOfflineVideo() {
    if (offlineVideo) {
      offlineVideo.close();
      offlineVideo = null;
    }
    offlineFrameIndex = -1;
    offlineCanvasDirty = true;
    offlineVideoSuspended = false;
    bgCanvasReady = false;
    bgCanvas.classList.remove('is-ready');
  }

  function applyVideoState(nowSec = clockTime) {
    if (!video.muted) video.muted = true;
    if (!video.defaultMuted) video.defaultMuted = true;
    if (!video.loop) video.loop = true;
    const rate = clamp(settings.videoSpeed, 0.25, 4);
    if (Math.abs(video.playbackRate - rate) > 0.001) {
      video.playbackRate = rate;
    }
    if (inOfflineMode) {
      if (!video.paused) video.pause();
      video.classList.remove('is-ready');
      if (!settings.videoMotion) {
        bgCanvasReady = false;
        bgCanvas.classList.remove('is-ready');
        offlineFrameIndex = -1;
      }
      return;
    }
    if (!allowRealtimeVideo || !settings.videoMotion || document.hidden) {
      if (!video.paused) video.pause();
      const shouldShow = Boolean(settings.videoMotion && video.readyState >= 2);
      if (video.classList.contains('is-ready') !== shouldShow) {
        video.classList.toggle('is-ready', shouldShow);
      }
      return;
    }
    if (video.readyState >= 2 && !video.classList.contains('is-ready')) {
      video.classList.add('is-ready');
    }
    if (videoPlayAttempt && nowSec - videoPlayAttemptAt > 1.8) {
      videoPlayAttempt = false;
    }
    if (video.paused && !videoPlayAttempt && !video.error && video.readyState >= 2 && nowSec - lastPlayTry > videoRetryGap) {
      lastPlayTry = nowSec;
      videoPlayAttempt = true;
      videoPlayAttemptAt = nowSec;
      if (video.ended || (Number.isFinite(video.duration) && video.duration > 0 && video.currentTime >= video.duration - 0.05)) {
        try { video.currentTime = 0; } catch {}
      }
      const promise = video.play();
      if (promise && typeof promise.then === 'function') {
        promise
          .then(() => {
            videoPlayAttempt = false;
            videoRetryGap = 0.8;
            videoError = '';
            if (inOfflineMode) {
              if (!video.paused) video.pause();
              video.classList.remove('is-ready');
              return;
            }
            if (settings.videoMotion && video.readyState >= 2) video.classList.add('is-ready');
          })
          .catch(err => {
            videoPlayAttempt = false;
            videoRetryGap = Math.min(2.5, videoRetryGap * 1.4);
            videoError = String(err?.message ?? err);
          });
      } else {
        videoPlayAttempt = false;
      }
    }
  }

  async function syncVideoOffline(timestamp) {
    if (!offlineVideoSuspended) {
      offlineVideoSuspended = true;
      video.muted = true;
      video.defaultMuted = true;
      video.loop = false;
      if (!video.paused) video.pause();
      video.classList.remove('is-ready');
    }
    if (!settings.videoMotion) {
      if (bgCanvasReady) {
        bgCanvasReady = false;
        bgCanvas.classList.remove('is-ready');
      }
      offlineFrameIndex = -1;
      return false;
    }
    try {
      if (!offlineVideo) {
        offlineVideo = window.museOfflineVideo.create(video.getAttribute('src') || 'assets/aurora-loop.webm');
      }
      const speed = clamp(settings.videoSpeed, 0.25, 4);
      const sample = await offlineVideo.getFrameAt(timestamp * speed);
      if (!sample || !sample.frame) {
        if (bgCanvasReady) {
          bgCanvasReady = false;
          bgCanvas.classList.remove('is-ready');
        }
        return false;
      }
      if (offlineCanvasDirty || sample.index !== offlineFrameIndex) {
        drawOfflineVideoFrame(sample.frame);
        offlineFrameIndex = sample.index;
      }
      videoError = '';
      if (!bgCanvasReady) {
        bgCanvasReady = true;
        bgCanvas.classList.add('is-ready');
      }
      return true;
    } catch (err) {
      videoError = String(err?.message ?? err);
      if (bgCanvasReady) {
        bgCanvasReady = false;
        bgCanvas.classList.remove('is-ready');
      }
      offlineFrameIndex = -1;
      return false;
    }
  }

  video.addEventListener('loadeddata', () => {
    video.playbackRate = clamp(settings.videoSpeed, 0.25, 4);
    if (!inOfflineMode && settings.videoMotion) video.classList.add('is-ready');
    applyVideoState();
  });
  video.addEventListener('canplay', () => applyVideoState());
  video.addEventListener('ended', () => {
    if (inOfflineMode || !settings.videoMotion) return;
    try { video.currentTime = 0; } catch {}
    clearTimeout(videoPauseTimer);
    videoPauseTimer = setTimeout(() => {
      if (!inOfflineMode && settings.videoMotion && !document.hidden) applyVideoState();
    }, 80);
  });
  video.addEventListener('pause', () => {
    if (inOfflineMode || !settings.videoMotion || document.hidden) return;
    clearTimeout(videoPauseTimer);
    videoPauseTimer = setTimeout(() => {
      if (!inOfflineMode && settings.videoMotion && !document.hidden && video.paused) applyVideoState();
    }, 450);
  });
  video.addEventListener('error', () => {
    if (inOfflineMode) return;
    videoError = 'MediaError ' + String(video.error?.code ?? 'unknown');
    video.classList.remove('is-ready');
  });

  function layoutStage() {
    const vw = window.innerWidth;
    const vh = window.innerHeight;
    const ratio = vw / Math.max(1, vh);
    const marginX = clamp(vw * 0.032, 20, 64);
    const marginY = clamp(vh * 0.05, 24, 68);

    let left, top, width, height, mode;

    if (ratio >= 1.15) {
      // Map the right-upper-mid negative sky space from the 3328x1920 cover transform.
      const scale = Math.max(vw / SRC_W, vh / SRC_H);
      const drawW = SRC_W * scale;
      const drawH = SRC_H * scale;
      const offsetX = (vw - drawW) * 0.5;
      const offsetY = (vh - drawH) * 0.5;

      const desiredLeft = offsetX + 0.585 * drawW;
      const desiredRight = offsetX + 0.955 * drawW;
      const desiredTop = offsetY + 0.185 * drawH;
      const desiredBottom = offsetY + 0.558 * drawH;

      const clampedLeft = clamp(desiredLeft, vw * 0.48, vw - marginX - 240);
      const clampedRight = clamp(desiredRight, clampedLeft + 240, vw - marginX);
      const clampedTop = clamp(desiredTop, marginY, vh * 0.36);
      const clampedBottom = clamp(desiredBottom, clampedTop + 190, vh - marginY);

      left = clampedLeft;
      top = clampedTop;
      width = clampedRight - clampedLeft;
      height = clampedBottom - clampedTop;
      mode = 'landscape';
    } else {
      // Bottom poster safe zone for portrait screens so the girl and aurora remain unobstructed above.
      width = Math.max(240, vw - marginX * 2);
      height = clamp(vh * 0.28, 200, 265);
      left = (vw - width) * 0.5;
      top = vh - height - clamp(vh * 0.095, 74, 98);
      mode = 'portrait';
    }

    stageRect = {left, top, width, height, mode};
    sceneStage.classList.toggle('is-portrait', mode === 'portrait');
    skyStage.classList.toggle('is-portrait', mode === 'portrait');
    skyStage.style.left = `${left.toFixed(1)}px`;
    skyStage.style.top = `${top.toFixed(1)}px`;
    skyStage.style.width = `${width.toFixed(1)}px`;
    skyStage.style.height = `${height.toFixed(1)}px`;

    stageScale = mode === 'portrait'
      ? clamp(width / 460, 0.76, 1.06)
      : clamp(Math.min(width / 740, height / 415), 0.62, 1.38);
    document.documentElement.style.setProperty('--stage-scale', stageScale.toFixed(4));
    resizeCanvas();
    media.fitSingleLine();
  }

  function resizeCanvas() {
    dpr = Math.min(window.devicePixelRatio || 1, MAX_DPR);
    const cw = Math.max(1, Math.round(spectrumZone.clientWidth * dpr));
    const ch = Math.max(1, Math.round(spectrumZone.clientHeight * dpr));
    if (canvas.width !== cw || canvas.height !== ch) {
      canvas.width = cw;
      canvas.height = ch;
    }
    if (glowCanvas.width !== cw || glowCanvas.height !== ch) {
      glowCanvas.width = cw;
      glowCanvas.height = ch;
    }
    const portrait = stageRect.mode === 'portrait';
    anchorX = portrait ? (nativeSpectrum() ? 0.32 : 0.24) : 0.5;
    anchorY = portrait ? 0.48 : 0.5;
    iceGeometry = {dpr, zone: spectrumZone.getBoundingClientRect(), time: 0};
    sceneStage.style.setProperty('--cover-origin', `${anchorX * 100}% ${anchorY * 100}%`);
    starfield.resize(MAX_DPR, anchorX, anchorY);
    aurora.resize(dpr, anchorX, anchorY);
    constellation.resize(MAX_DPR);
    dissolve.resize(MAX_DPR);
    offlineCanvasDirty = true;
    if (inOfflineMode) ensureOfflineCanvasSize();
    if (preview) schedulePreview();
  }

  function schedulePreview() {
    if (preview && !rafId && !document.hidden) {
      rafId = requestAnimationFrame(previewTick);
    }
  }

  function commitOfflineFrame() {
    if (document.hidden) return Promise.resolve();
    return new Promise(resolve => requestAnimationFrame(resolve));
  }

  function fillPreviewBands(t) {
    const pulse = 0.5 + 0.5 * Math.sin(t * 2.1);
    const accent = Math.pow(Math.max(0, Math.sin(t * 2.65)), 6) * 0.34;
    for (let i = 0; i < previewBands.length; i++) {
      const p = i / (previewBands.length - 1);
      const envelope = Math.pow(1 - p, 0.72) * (0.28 + 0.72 * Math.sin(Math.PI * Math.pow(p, 0.68)));
      const wave1 = 0.52 + 0.48 * Math.sin(p * 11.5 - t * 2.2);
      const wave2 = 0.5 + 0.5 * Math.sin(p * 25.0 + t * 3.4);
      const shimmer = Math.pow(Math.max(0, Math.sin(p * 37.0 - t * 4.8)), 4) * 0.24;
      previewBands[i] = clamp(
        (0.11 + 0.54 * wave1 * (0.62 + 0.38 * wave2) + accent * (1 - p * 0.55) + shimmer) * envelope * (0.82 + 0.24 * pulse),
        0,
        0.96
      );
    }
  }

  function sampleBandEnergy(index, total, sourceBands) {
    if (!sourceBands.length) return 0;
    const unique = settings.spectrumMirror ? Math.ceil(total / 2) : total;
    const group = settings.spectrumMirror ? Math.floor(Math.abs(index - (total - 1) / 2)) : index;
    if (sourceBands.length < unique && sourceBands.length > 1) {
      const pos = (group * (sourceBands.length - 1)) / Math.max(1, unique - 1);
      const lo = Math.floor(pos);
      const hi = Math.min(sourceBands.length - 1, lo + 1);
      const frac = pos - lo;
      const val = (Number(sourceBands[lo]) || 0) * (1 - frac) + (Number(sourceBands[hi]) || 0) * frac;
      return softCeiling(val * settings.gain);
    }
    const low = Math.floor((group * sourceBands.length) / unique);
    const high = Math.max(low + 1, Math.floor(((group + 1) * sourceBands.length) / unique));
    let peak = 0;
    for (let j = low; j < high; j++) {
      peak = Math.max(peak, Number(sourceBands[j]) || 0);
    }
    return softCeiling(peak * settings.gain);
  }

  function sampleLinearEnergy(index, total, sourceBands) {
    if (!sourceBands.length) return 0;
    const low = Math.floor((index * sourceBands.length) / total);
    const high = Math.max(low + 1, Math.floor(((index + 1) * sourceBands.length) / total));
    let peak = 0;
    for (let j = low; j < high; j++) {
      peak = Math.max(peak, Number(sourceBands[j]) || 0);
    }
    return clamp(peak * settings.gain, 0, 1);
  }

  function drawHorizonThread(targetCtx, width, baseY, alpha) {
    if (alpha <= 0.004) return;
    const grad = targetCtx.createLinearGradient(0, baseY, width, baseY);
    grad.addColorStop(0, 'rgba(130, 232, 224, 0)');
    grad.addColorStop(0.16, rgba([166, 236, 245], alpha * 0.45));
    grad.addColorStop(0.5, rgba([232, 246, 255], alpha * 0.78));
    grad.addColorStop(0.84, rgba([196, 178, 255], alpha * 0.45));
    grad.addColorStop(1, 'rgba(196, 178, 255, 0)');
    targetCtx.fillStyle = grad;
    targetCtx.fillRect(0, baseY - 0.5 * dpr, width, Math.max(1, 1.15 * dpr));
  }

  function drawPeakStar(targetCtx, x, y, arm, coreR, color, alpha) {
    const haloR = arm * 0.85;
    const halo = targetCtx.createRadialGradient(x, y, 0, x, y, haloR);
    halo.addColorStop(0, rgba(color, alpha * 0.34));
    halo.addColorStop(1, rgba(color, 0));
    targetCtx.fillStyle = halo;
    targetCtx.beginPath();
    targetCtx.arc(x, y, haloR, 0, Math.PI * 2);
    targetCtx.fill();

    // Hairline 4-point radiating rays fading cleanly from center to tip.
    const thin = Math.max(0.55 * dpr, coreR * 0.65);
    targetCtx.save();
    targetCtx.translate(x, y);

    const hGrad = targetCtx.createLinearGradient(-arm, 0, arm, 0);
    hGrad.addColorStop(0, rgba(color, 0));
    hGrad.addColorStop(0.5, rgba([252, 254, 255], alpha * 0.9));
    hGrad.addColorStop(1, rgba(color, 0));
    targetCtx.fillStyle = hGrad;
    targetCtx.fillRect(-arm, -thin * 0.5, arm * 2, thin);

    const vGrad = targetCtx.createLinearGradient(0, -arm, 0, arm);
    vGrad.addColorStop(0, rgba(color, 0));
    vGrad.addColorStop(0.5, rgba([252, 254, 255], alpha * 0.9));
    vGrad.addColorStop(1, rgba(color, 0));
    targetCtx.fillStyle = vGrad;
    targetCtx.fillRect(-thin * 0.5, -arm, thin, arm * 2);

    targetCtx.fillStyle = rgba([255, 255, 255], alpha * 0.95);
    targetCtx.beginPath();
    targetCtx.arc(0, 0, coreR, 0, Math.PI * 2);
    targetCtx.fill();
    targetCtx.restore();
  }

  function ensureBarSprites() {
    const bKey = `${barCount}|${settings.spectrumColorMode}|${settings.accentColor}|${settings.spectrumMirror ? 1 : 0}`;
    if (barAtlasKey !== bKey) {
      barAtlasKey = bKey;
      barAtlas.width = Math.max(1, barCount);
      barAtlas.height = BAR_ATLAS_H;
      barAtlasCtx.clearRect(0, 0, barAtlas.width, BAR_ATLAS_H);
      for (let i = 0; i < barCount; i++) {
        const u = barCount > 1 ? i / (barCount - 1) : 0.5;
        const color = sampleColor(u);
        const tipColor = mixRgb(color, [250, 253, 255], 0.72);
        const grad = barAtlasCtx.createLinearGradient(0, BAR_ATLAS_H, 0, 0);
        grad.addColorStop(0, rgba(color, 0.07));
        grad.addColorStop(0.32, rgba(color, 0.55));
        grad.addColorStop(0.84, rgba(color, 0.92));
        grad.addColorStop(1, rgba(tipColor, 1));
        barAtlasCtx.fillStyle = grad;
        barAtlasCtx.fillRect(i, 0, 1, BAR_ATLAS_H);
      }
    }
    const pKey = `${settings.spectrumColorMode}|${settings.accentColor}|${settings.spectrumMirror ? 1 : 0}`;
    if (peakAtlasKey !== pKey) {
      peakAtlasKey = pKey;
      peakStarAtlas.width = PEAK_BUCKETS * PEAK_CELL;
      peakStarAtlas.height = PEAK_CELL;
      peakStarAtlasCtx.clearRect(0, 0, peakStarAtlas.width, PEAK_CELL);
      for (let b = 0; b < PEAK_BUCKETS; b++) {
        const u = PEAK_BUCKETS > 1 ? b / (PEAK_BUCKETS - 1) : 0.5;
        const color = sampleColor(u);
        const tipColor = mixRgb(color, [250, 253, 255], 0.72);
        drawPeakStar(peakStarAtlasCtx, b * PEAK_CELL + PEAK_CELL * 0.5, PEAK_CELL * 0.5,
          PEAK_BASE_ARM, 4.2, tipColor, 1);
      }
    }
  }

  function drawBars(targetCtx, width, height, alpha) {
    const padX = width * 0.026;
    const usableW = Math.max(1, width - padX * 2);
    const baseY = height - Math.round(8 * dpr);
    const maxH = Math.max(8, baseY - Math.round(14 * dpr));
    const step = usableW / barCount;
    const barW = clamp(step * 0.26, 0.85 * dpr, 1.8 * dpr);

    ensureBarSprites();
    drawHorizonThread(targetCtx, width, baseY, alpha * 0.42);

    const baseArm = clamp(step * 0.48, 1.8 * dpr, 3.4 * dpr);
    const prevAlpha = targetCtx.globalAlpha;

    for (let i = 0; i < barCount; i++) {
      const value = heights[i];
      const peakVal = peaks[i];
      if (value < 0.002 && peakVal < 0.008) continue;

      const u = barCount > 1 ? i / (barCount - 1) : 0.5;
      const edgeFade = Math.min(1, Math.min(u, 1 - u) * 7.5);
      const localAlpha = alpha * (0.28 + 0.72 * edgeFade);
      const x = padX + (i + 0.5) * step;

      if (value >= 0.002) {
        const barH = Math.max(2 * dpr, value * maxH);
        const topY = baseY - barH;
        targetCtx.globalAlpha = localAlpha;
        targetCtx.drawImage(barAtlas, i, 0, 1, BAR_ATLAS_H, x - barW * 0.5, topY, barW, barH);
      }

      if (peakVal > value + 0.012 && peakVal > 0.018) {
        const lift = clamp((peakVal - value) * 10, 0, 3.2) * dpr;
        const py = baseY - peakVal * maxH - 2.4 * dpr - lift * 0.3;
        const arm = baseArm * (0.68 + 0.52 * peakVal);
        const starAlpha = localAlpha * clamp((peakVal - 0.018) * 2.4, 0, 0.92);
        const bucket = Math.min(PEAK_BUCKETS - 1, Math.floor(u * (PEAK_BUCKETS - 1) + 0.5));
        const drawSize = arm * (PEAK_CELL / PEAK_BASE_ARM);
        targetCtx.globalAlpha = starAlpha;
        targetCtx.drawImage(peakStarAtlas, bucket * PEAK_CELL, 0, PEAK_CELL, PEAK_CELL,
          x - drawSize * 0.5, py - drawSize * 0.5, drawSize, drawSize);
      }
    }
    targetCtx.globalAlpha = prevAlpha;
  }

  function traceSmoothPath(targetCtx, points) {
    if (points.length < 2) return;
    targetCtx.moveTo(points[0].x, points[0].y);
    for (let i = 1; i < points.length - 1; i++) {
      const midX = (points[i].x + points[i + 1].x) * 0.5;
      const midY = (points[i].y + points[i + 1].y) * 0.5;
      targetCtx.quadraticCurveTo(points[i].x, points[i].y, midX, midY);
    }
    const last = points[points.length - 1];
    targetCtx.lineTo(last.x, last.y);
  }

  function drawRibbon(targetCtx, width, height, alpha) {
    const padX = width * 0.025;
    const usableW = Math.max(1, width - padX * 2);
    const baseY = height - Math.round(8 * dpr);
    const maxH = Math.max(8, baseY - Math.round(14 * dpr));

    drawHorizonThread(targetCtx, width, baseY, alpha * 0.34);

    const points = [];
    const echoPoints = [];
    for (let i = 0; i < RIBBON_POINTS; i++) {
      const u = i / (RIBBON_POINTS - 1);
      const srcIdx = u * (barCount - 1);
      const lo = Math.floor(srcIdx);
      const hi = Math.min(barCount - 1, lo + 1);
      const frac = srcIdx - lo;
      const v0 = heights[Math.max(0, lo - 1)];
      const v1 = heights[lo];
      const v2 = heights[hi];
      const v3 = heights[Math.min(barCount - 1, hi + 1)];
      const smooth = (v0 * 0.16 + (v1 + (v2 - v1) * frac) * 0.68 + v3 * 0.16);
      const edgeTaper = Math.sin(u * Math.PI);
      const eased = smooth * Math.pow(edgeTaper, 0.38);
      const x = padX + u * usableW;
      points.push({x, y: baseY - eased * maxH});
      echoPoints.push({x, y: baseY - Math.min(1, eased * 0.66) * maxH});
    }

    const horizGrad = targetCtx.createLinearGradient(padX, 0, padX + usableW, 0);
    for (let s = 0; s <= 4; s++) {
      const u = s / 4;
      const edge = s === 0 || s === 4 ? 0.08 : 1;
      horizGrad.addColorStop(u, rgba(sampleColor(u), alpha * edge));
    }

    // Soft translucent aurora curtain fill under the curve.
    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, points);
    targetCtx.lineTo(points[points.length - 1].x, baseY);
    targetCtx.lineTo(points[0].x, baseY);
    targetCtx.closePath();
    const veilGrad = targetCtx.createLinearGradient(0, baseY - maxH, 0, baseY);
    veilGrad.addColorStop(0, rgba(sampleColor(0.5), alpha * 0.52));
    veilGrad.addColorStop(0.5, rgba(sampleColor(0.25), alpha * 0.22));
    veilGrad.addColorStop(1, 'rgba(112, 240, 212, 0)');
    targetCtx.fillStyle = veilGrad;
    targetCtx.fill();
    targetCtx.restore();

    // Secondary soft inner echo ribbon.
    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, echoPoints);
    targetCtx.strokeStyle = horizGrad;
    targetCtx.globalAlpha = 0.52;
    targetCtx.lineWidth = Math.max(1.1, 1.45 * dpr);
    targetCtx.lineCap = 'round';
    targetCtx.stroke();
    targetCtx.restore();

    // Primary luminous aurora crest line.
    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, points);
    targetCtx.strokeStyle = horizGrad;
    targetCtx.lineWidth = Math.max(1.6, 2.3 * dpr);
    targetCtx.lineCap = 'round';
    targetCtx.lineJoin = 'round';
    targetCtx.stroke();
    targetCtx.restore();
  }

  function step(timestamp, delta, mode = 'realtime', warmup = false) {
    const offline = mode === 'offline';
    clockTime = timestamp;
    if (audioPendingStamp) {
      audioReceivedAt = timestamp;
      audioPendingStamp = false;
    }
    let elapsedSec = Math.max(0, Number(delta) || 0);
    if (!offline) {
      const limitFps = Number(settings.frameRate);
      if (Number.isFinite(limitFps) && limitFps > 0) {
        const minInterval = 1 / limitFps - (preview ? 0.0005 : 0.003);
        const since = timestamp - lastRealtimeFrame;
        if (lastRealtimeFrame !== -Infinity && since < minInterval) {
          if (preview) schedulePreview();
          return;
        }
      }
      if (lastRealtimeFrame !== -Infinity) elapsedSec = Math.max(0, timestamp - lastRealtimeFrame);
    }
    lastRealtimeFrame = timestamp;
    const dtSec = offline ? Math.max(0, elapsedSec) : clamp(elapsedSec, 0, 0.2);
    const dt = dtSec * 1000;

    if (!offline) {
      allowRealtimeVideo = true;
      applyVideoState(timestamp);
    }

    const syntheticActive = preview && !previewSilent && !previewPaused;
    let currentBeat = 0;
    let currentOnset = 0;
    if (syntheticActive) {
      fillPreviewBands(timestamp);
      bands = previewBands;
      currentBeat = Math.pow(Math.max(0, Math.sin(timestamp * 2.65)), 8);
      currentOnset = Math.pow(Math.max(0, Math.sin(timestamp * 5.3 + 0.4)), 12) * 0.85;
    }

    if (!syntheticActive && !offline && bands.length > 0 && timestamp - audioReceivedAt >= 0.505) {
      bands = [];
    }

    const liveAudio = syntheticActive || (bands.length > 0 && (offline || timestamp - audioReceivedAt < 0.505));
    if (!syntheticActive) {
      currentBeat = liveAudio ? beatPulse : 0;
      currentOnset = liveAudio ? onsetPulse : 0;
      beatPulse *= Math.exp(-dt / 180);
      onsetPulse *= Math.exp(-dt / 140);
    }
    const decay = settings.releaseMs > 0 ? Math.exp(-dt / settings.releaseMs) : 0;
    const peakGravity = dtSec * 1.45;
    const iceOn = settings.showSpectrum && settings.spectrumStyle === 'cloud-ice';
    const reflectedDecay = iceOn ? Math.exp(-dt / 170) : 0;
    let reflection = 0;

    let maxHeight = 0;
    let maxInput = 0;
    let energySum = 0;
    for (let i = 0; i < barCount; i++) {
      const target = liveAudio && settings.showSpectrum ? sampleBandEnergy(i, barCount, bands) : 0;
      const rawEnergy = liveAudio ? sampleBandEnergy(i, barCount, bands) : 0;
      energySum += rawEnergy;
      if (target > maxInput) maxInput = target;
      let nextVal = Math.max(target, heights[i] * decay);
      if (nextVal < 0.0012 && target === 0) nextVal = 0;
      heights[i] = nextVal;
      if (nextVal > maxHeight) maxHeight = nextVal;
      if (iceOn) {
        iceLevels[i] = nextVal;
        iceTails[i] = Math.max(nextVal, iceTails[i] * reflectedDecay);
        reflection = Math.max(reflection, iceTails[i]);
      }

      if (nextVal >= peaks[i]) {
        peaks[i] = nextVal;
        peakVel[i] = 0;
      } else if (peaks[i] > 0) {
        peakVel[i] += peakGravity;
        peaks[i] = Math.max(nextVal, peaks[i] - peakVel[i] * dtSec);
        if (peaks[i] < 0.002 && nextVal === 0) {
          peaks[i] = 0;
          peakVel[i] = 0;
        }
      }
    }

    const avgEnergy = clamp(energySum / barCount * 1.65, 0, 1);
    starfield.draw(timestamp * 1000, dt, settings, {
      beatPulse: currentBeat,
      onsetPulse: currentOnset,
      energy: liveAudio ? avgEnergy : 0
    }, warmup);

    const constellationOn = settings.showSpectrum && settings.spectrumStyle === 'constellation';
    const nativeOn = nativeSpectrum();
    if (nativeOn) {
      aurora.update(liveAudio ? bands : [], settings.gain, Math.max(currentBeat, currentOnset), settings.releaseMs, dt);
      if (!warmup) {
        const frame = offline ? (bgCanvasReady ? bgCanvas : poster) :
          (settings.videoMotion && video.readyState >= 2 ? video : poster);
        const stamp = frame === poster ? 0 : offline ? offlineFrameIndex : Math.floor(video.currentTime * 24);
        aurora.draw(frame === poster && !poster.naturalWidth ? null : frame, stamp, timestamp, settings);
      }
    } else if (!warmup) {
      aurora.hide();
    }
    let constellationMoving = false;
    if (constellationOn) {
      const segmentCount = clamp(Math.round(settings.constellationSegments), 16, 64);
      constellation.configure(segmentCount);
      for (let i = 0; i < segmentCount; i++) {
        constellationLevels[i] = liveAudio ? sampleLinearEnergy(i, segmentCount, bands) : 0;
      }
      constellationMoving = constellation.update(timestamp, dt, constellationLevels, {
        beat: currentBeat,
        onset: currentOnset,
        energy: liveAudio ? avgEnergy : 0
      });
      if (!warmup) {
        constellation.setAvoidRect(mediaZone.classList.contains('is-hidden') ? null : mediaZone.getBoundingClientRect());
        constellation.draw(settings.glowStrength);
      }
    } else if (constellation.isActive()) {
      constellation.reset();
      if (!warmup) constellation.clear();
    }

    const hasEnergy = settings.showSpectrum && (maxInput > 0.004 || maxHeight > 0.004);
    media.setAudioActive(liveAudio && (maxInput > 0.004 || avgEnergy > 0.008));
    const mediaMoving = media.step(timestamp, dtSec);

    if (hasEnergy) {
      presence = Math.min(1, presence + dt / 260);
    } else {
      presence = Math.max(0, presence - dt / 680);
    }

    if (!warmup) {
      const w = canvas.width;
      const h = canvas.height;
      ctx.clearRect(0, 0, w, h);

      if (iceOn) {
        if (reflection > .002) {
          iceGeometry.time = timestamp;
          ice.draw(iceLevels, iceTails, Math.max(currentBeat, currentOnset), settings.glowStrength, iceGeometry);
          framesDrawn++;
        } else ice.hide();
      } else if (presence > 0.002 && settings.showSpectrum && !constellationOn && !nativeOn) {
        glowCtx.clearRect(0, 0, w, h);
        if (settings.spectrumStyle === 'ribbon') {
          drawRibbon(glowCtx, w, h, presence);
        } else {
          drawBars(glowCtx, w, h, presence);
        }

        if (settings.glowStrength > 0.01) {
          ctx.save();
          ctx.globalCompositeOperation = 'lighter';
          ctx.filter = `blur(${(5.5 * dpr).toFixed(2)}px)`;
          ctx.globalAlpha = clamp(settings.glowStrength * 0.56, 0, 0.92);
          ctx.drawImage(glowCanvas, 0, 0);
          ctx.filter = 'none';
          ctx.restore();
        }

        ctx.drawImage(glowCanvas, 0, 0);
        framesDrawn++;
      }
    }

    const dissolveActive = settings.lyricDissolve ? dissolve.draw(dt, warmup) : false;
    const stillMoving = settings.showStars || dissolveActive || mediaMoving || syntheticActive || constellationMoving || presence > 0.002 || maxHeight > 0.001 || reflection > .002;
    if (!warmup && preview && stillMoving) {
      schedulePreview();
    }
  }

  function previewTick(ms) {
    rafId = 0;
    const timestamp = ms / 1000;
    const delta = previewLastTime === null ? 0 : Math.min(0.1, Math.max(0, timestamp - previewLastTime));
    previewLastTime = timestamp;
    step(timestamp, delta, 'realtime');
  }

  function receiveAudio(data) {
    if (streamId !== data.streamId) {
      streamId = data.streamId;
      iceTails.fill(0);
      beatPulse = onsetPulse = 0;
      heights.fill(0);
      peaks.fill(0);
      peakVel.fill(0);
      constellation.reset();
      aurora.reset();
    }
    bands = data.bands;
    beatPulse = Math.max(beatPulse, clamp(Number(data.beatPulse) || 0, 0, 1));
    onsetPulse = Math.max(onsetPulse, clamp(Number(data.onsetPulse) || 0, 0, 1));
    audioPendingStamp = true;
    if (preview) schedulePreview();
  }

  function updateSettings(values) {
    const prevMirror = settings.spectrumMirror;
    const prevStyle = settings.spectrumStyle;
    const wasNative = nativeSpectrum();
    window.museAuroraSettings.merge(settings, values);
    const nativeOn = nativeSpectrum();
    skyStage.classList.toggle('native', nativeOn);
    if (wasNative !== nativeOn && stageRect.width) resizeCanvas();
    if (!nativeOn) aurora.reset();
    const reset = prevMirror !== settings.spectrumMirror || prevStyle !== settings.spectrumStyle || !settings.showSpectrum;
    if (reset) {
      iceTails.fill(0);
      ice.hide();
    }
    const nextCount = settings.spectrumStyle === 'cloud-ice' ? iceLevels.length : clamp(Math.round(settings.barCount), 40, 256);
    if (nextCount !== barCount) {
      barCount = nextCount;
      heights = new Float64Array(barCount);
      peaks = new Float64Array(barCount);
      peakVel = new Float64Array(barCount);
    } else if (reset) {
      heights.fill(0);
      peaks.fill(0);
      peakVel.fill(0);
    }
    const rootStyle = document.documentElement.style;
    document.documentElement.dataset.fontStyle = settings.fontStyle;
    rootStyle.setProperty('--video-brightness', String(settings.videoBrightness));
    rootStyle.setProperty('--vignette-alpha', String(settings.vignette));
    rootStyle.setProperty('--lyric-scale', String(settings.lyricScale));
    if (!settings.lyricDissolve) {
      dissolve.clear();
    }
    applyVideoState();
    media.setSettings(settings);
    if (preview) schedulePreview();
  }

  window.addEventListener('resize', () => {
    dissolve.clear();
    layoutStage();
  });
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) dissolve.clear();
    applyVideoState();
    if (!document.hidden && preview) {
      previewLastTime = null;
      schedulePreview();
    }
  });

  window.addEventListener('pagehide', () => {
    disposeOfflineVideo();
  });

  window.museAuroraDebug = Object.freeze({
    state() {
      const wcState = offlineVideo ? offlineVideo.getState() : null;
      return {
        video: inOfflineMode && wcState ? {
          readyState: wcState.ready && offlineFrameIndex >= 0 ? 4 : 0,
          width: wcState.width,
          height: wcState.height,
          duration: wcState.duration,
          currentTime: wcState.currentTime,
          playbackRate: clamp(settings.videoSpeed, 0.25, 4),
          paused: true,
          muted: true,
          error: videoError || wcState.error
        } : {
          readyState: video.readyState,
          width: video.videoWidth,
          height: video.videoHeight,
          duration: Number.isFinite(video.duration) ? video.duration : 0,
          currentTime: video.currentTime,
          playbackRate: video.playbackRate,
          paused: video.paused,
          muted: video.muted,
          error: videoError
        },
        offlineVideo: wcState,
        posterLoaded: poster.complete && poster.naturalWidth > 0,
        settings: {...settings},
        aurora: aurora.state(),
        media: media.getState(),
        spectrum: {
          presence,
          framesDrawn,
          canvasWidth: canvas.width,
          canvasHeight: canvas.height
        },
        stars: starfield.state(),
        constellation: constellation.state(),
        dissolve: dissolve.state(),
        stageRect: {...stageRect}
      };
    }
  });

  if (bridge) {
    bridge.addEventListener('message', ({data}) => {
      if (data?.version !== 1) return;
      if (data.type === 'settings' && data.values) updateSettings(data.values);
      else if (data.type === 'audio' && Array.isArray(data.bands)) receiveAudio(data);
      else if (data.type === 'media' || data.type === 'mediaPosition') media.receive(data);
      else if (data.type === 'frame' && Number.isFinite(data.timestamp) && Number.isFinite(data.delta)) {
        if (data.mode === 'offline') {
          const frameIndex = data.frameIndex;
          const ts = data.timestamp;
          const dt = data.delta;
          const warmup = Boolean(data.warmup);
          offlineQueue = offlineQueue.then(async () => {
            inOfflineMode = true;
            allowRealtimeVideo = false;
            if (!warmup) await syncVideoOffline(ts);
            step(ts, dt, 'offline', warmup);
            if (!warmup) await commitOfflineFrame();
            if (Number.isInteger(frameIndex)) bridge.postMessage({type: 'frameDone', version: 1, frameIndex});
          });
        } else if (!document.hidden) {
          if (inOfflineMode) disposeOfflineVideo();
          inOfflineMode = false;
          allowRealtimeVideo = true;
          step(data.timestamp, data.delta, 'realtime');
        }
      }
    });
    updateSettings({});
    layoutStage();
    bridge.postMessage({type: 'ready', version: 1, capabilities: {frameClock: true, parallelSlice: true}});
  } else {
    updateSettings(window.museAuroraSettings.fromQuery(location.search));
    layoutStage();
    media.startPreview({
      silent: previewSilent,
      empty: previewEmpty,
      paused: previewPaused,
      instrumental: previewInstrumental,
      dissolveDemo: previewDissolveDemo
    });
    schedulePreview();
  }
})();
