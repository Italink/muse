(() => {
  'use strict';

  const SRC_W = 1920;
  const SRC_H = 1080;
  const STATE_A_DUR_FALLBACK = 114 / 24;
  const STATE_B_DUR_FALLBACK = 243 / 24;
  const RIBBON_POINTS = 72;
  const MAX_DPR = 1.5;

  const bridge = window.muse ?? window.chrome?.webview;
  const query = new URLSearchParams(location.search);
  const preview = !bridge;
  const previewSilent = query.get('silent') === '1';
  const previewEmpty = query.get('empty') === '1';
  const previewPaused = query.get('paused') === '1';
  const previewInstrumental = query.get('instrumental') === '1';

  const poster = document.querySelector('#poster');
  const vidA = document.querySelector('#vid-a');
  const vidB = document.querySelector('#vid-b');
  const bgCanvas = document.querySelector('#bg-canvas');
  const bgCtx = bgCanvas.getContext('2d', {alpha: false});
  const atmoCanvas = document.querySelector('#atmosphere');
  const lyricFxCanvas = document.querySelector('#lyric-fx');
  const voidStage = document.querySelector('#void-stage');
  const idleClockEl = document.querySelector('#idle-clock');
  const clockHoursEl = document.querySelector('#clock-hours');
  const clockMinutesEl = document.querySelector('#clock-minutes');
  const clockColonTopEl = document.querySelector('#clock-colon-top');
  const clockColonBotEl = document.querySelector('#clock-colon-bot');
  const clockDateEl = document.querySelector('#clock-date');
  const clockSubEl = document.querySelector('#clock-sub');
  const clockRuleEl = document.querySelector('#clock-rule');
  const spectrumZone = document.querySelector('#spectrum-zone');
  const canvas = document.querySelector('#spectrum');
  const ctx = canvas.getContext('2d');
  const glCanvas = document.querySelector('#spectrum-gl');
  const webglSpec = glCanvas && window.museItachiWebGL ? window.museItachiWebGL.createWebGLSpectrum(glCanvas) : null;

  const glowCanvas = document.createElement('canvas');
  const glowCtx = glowCanvas.getContext('2d');
  const BAR_ATLAS_H = 128;
  const PEAK_BUCKETS = 32;
  const PEAK_CELL = 32;
  const barAtlas = document.createElement('canvas');
  const barAtlasCtx = barAtlas.getContext('2d');
  const reflectAtlas = document.createElement('canvas');
  const reflectAtlasCtx = reflectAtlas.getContext('2d');
  const peakInkAtlas = document.createElement('canvas');
  const peakInkAtlasCtx = peakInkAtlas.getContext('2d');
  let barAtlasKey = '';
  let peakAtlasKey = '';

  const settings = {...window.museItachiSettings.defaults};
  const atmosphere = window.museItachiAtmosphere.createAtmosphere(atmoCanvas);
  const dissolve = window.museItachiDissolve.createDissolveEngine(lyricFxCanvas);

  let clockTime = 0;
  let lastAwakeningEnd = -10;
  let activeState = 'A';
  let pendingAwaken = false;
  let awakeningFactor = 0;
  let lastAwakenCss = '';

  const media = window.museItachiMedia.createController(settings, {
    dissolve,
    getStageScale() {
      return stageScale;
    },
    getAwakening() {
      return awakeningFactor;
    },
    onTrackChange() {
      if (settings.awakeningMode === 'hybrid' && settings.awakeningAudioTrigger) {
        armAwakening(12);
      }
    }
  });

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
  const smoothstep = (lo, hi, x) => {
    const t = clamp((x - lo) / Math.max(hi - lo, 1e-6), 0, 1);
    return t * t * (3 - 2 * t);
  };

  let barCount = settings.barCount;
  let heights = new Float64Array(barCount);
  let prevHeights = new Float64Array(barCount);
  let peaks = new Float64Array(barCount);
  let peakVel = new Float64Array(barCount);
  const previewBands = new Float32Array(256);

  const MAX_INK_DROPS = 96;
  const MAX_INK_SMOKE = 26;
  const MAX_SPEC_FEATHERS = 6;
  const inkDrops = [];
  const inkSmoke = [];
  const specFeathers = [];
  let specRngState = 133791;
  let smokeEmitCarry = 0;
  let featherCooldown = 0;

  function specRand() {
    specRngState = (Math.imul(specRngState, 1664525) + 1013904223) >>> 0;
    return specRngState / 4294967296;
  }

  function hash1D(n) {
    let x = Math.imul(n | 0, 374761393);
    x = Math.imul(x ^ (x >>> 13), 1274126177);
    return ((x ^ (x >>> 16)) >>> 0) / 4294967296;
  }

  let bands = preview && !previewSilent && !previewPaused ? previewBands : [];
  let streamId = null;
  let audioReceivedAt = -Infinity;
  let audioPendingStamp = false;
  let beatPulse = 0;
  let onsetPulse = 0;
  let lastRealtimeFrame = -Infinity;
  let previewLastTime = null;
  let rafId = 0;
  let dpr = 1;
  let presence = 0;
  let inOfflineMode = false;
  let allowRealtimeVideo = false;
  let videoError = '';
  let offlineVideoA = null;
  let offlineVideoB = null;
  let offlineFrameKey = '';
  let offlineCanvasDirty = true;
  let offlineVideoSuspended = false;
  let bgCanvasReady = false;
  let framesDrawn = 0;
  let offlineQueue = Promise.resolve();
  let stageRect = {left: 0, top: 0, width: 0, height: 0, mode: 'landscape'};
  let stageScale = 1;
  let lastClockKey = '';
  let clockVisiblePrev = false;
  let highEnergyHold = 0;
  let clockOpacity = 0;

  function paletteIndex(pal) {
    if (pal === 'silver') return 1;
    if (pal === 'crimson') return 2;
    if (pal === 'custom') return 3;
    return 0;
  }

  function isWebGLStyle(style) {
    return Boolean(webglSpec && webglSpec.supported && webglSpec.hasStyle(style));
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

  function samplePalette(u, awaken) {
    const pal = settings.spectrumPalette;
    const t = settings.spectrumMirror ? 1 - Math.abs(u * 2 - 1) : 1 - u;
    if (pal === 'silver') {
      return mixRgb([124, 128, 136], [234, 236, 240], t * 0.88);
    }
    if (pal === 'crimson') {
      return mixRgb([94, 20, 26], [198, 42, 50], t * 0.88);
    }
    if (pal === 'custom') {
      const base = hexToRgb(settings.accentColor);
      const lift = mixRgb(base, [238, 240, 244], 0.36);
      return mixRgb(base, lift, t * 0.58);
    }
    // Heavy B&W sumi-e monochrome with a restrained cinnabar whisper during awakening or peak surge.
    const mono = mixRgb([126, 130, 138], [236, 238, 242], t * 0.90);
    const cinnabar = [188, 34, 44];
    const tintMix = clamp(awaken * 0.44 + t * awaken * 0.16, 0, 0.56);
    return mixRgb(mono, cinnabar, tintMix);
  }

  function sampleReflectionColor(u, awaken) {
    const pal = settings.spectrumPalette;
    const t = settings.spectrumMirror ? 1 - Math.abs(u * 2 - 1) : 1 - u;
    if (pal === 'silver') {
      return mixRgb([56, 60, 66], [118, 122, 130], t * 0.78);
    }
    if (pal === 'crimson') {
      return mixRgb([72, 16, 22], [136, 28, 36], t * 0.82);
    }
    if (pal === 'custom') {
      return mixRgb(hexToRgb(settings.accentColor), [26, 28, 34], 0.54);
    }
    const inkPool = mixRgb([58, 62, 70], [122, 126, 134], t * 0.78);
    const darkCinnabar = [142, 26, 36];
    return mixRgb(inkPool, darkCinnabar, clamp(awaken * 0.46, 0, 0.54));
  }

  function armAwakening(minCooldown = 14) {
    if (inOfflineMode || !settings.videoMotion || settings.awakeningMode === 'idle-only') return false;
    if (activeState !== 'A' || pendingAwaken) return false;
    if (clockTime - lastAwakeningEnd < minCooldown) return false;
    if (vidB.readyState < 2) return false;
    pendingAwaken = true;
    vidA.loop = false;
    return true;
  }

  function stateBAwakeningEnvelope(localTime) {
    // Matches SBv14C timing: eyes open & spin f55..f102 (2.29s..4.25s), hold 4.25s..7.65s, close f184..f194 (7.65s..8.08s).
    return smoothstep(2.29, 4.25, localTime) * (1 - smoothstep(7.65, 8.08, localTime));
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
      sx = (fw - sw) * 0.5;
    } else if (srcAspect < dstAspect) {
      sh = fw / dstAspect;
      sy = (fh - sh) * 0.5;
    }
    bgCtx.imageSmoothingEnabled = true;
    bgCtx.imageSmoothingQuality = 'high';
    bgCtx.drawImage(frame, sx, sy, sw, sh, 0, 0, cw, ch);
    offlineCanvasDirty = false;
  }

  function disposeOfflineVideos() {
    if (offlineVideoA) {
      offlineVideoA.close();
      offlineVideoA = null;
    }
    if (offlineVideoB) {
      offlineVideoB.close();
      offlineVideoB = null;
    }
    offlineFrameKey = '';
    offlineCanvasDirty = true;
    offlineVideoSuspended = false;
    bgCanvasReady = false;
    bgCanvas.classList.remove('is-ready');
  }

  function applyVideoState() {
    const rate = clamp(settings.videoSpeed, 0.5, 2);
    for (const v of [vidA, vidB]) {
      v.muted = true;
      v.defaultMuted = true;
      if (Math.abs(v.playbackRate - rate) > 0.001) v.playbackRate = rate;
    }

    if (inOfflineMode) {
      if (!vidA.paused) vidA.pause();
      if (!vidB.paused) vidB.pause();
      vidA.classList.remove('is-active');
      vidB.classList.remove('is-active');
      if (!settings.videoMotion) {
        bgCanvasReady = false;
        bgCanvas.classList.remove('is-ready');
        offlineFrameKey = '';
      }
      return;
    }

    if (!allowRealtimeVideo || !settings.videoMotion || document.hidden) {
      if (!vidA.paused) vidA.pause();
      if (!vidB.paused) vidB.pause();
      if (!settings.videoMotion) {
        vidA.classList.remove('is-active');
        vidB.classList.remove('is-active');
      }
      return;
    }

    if (settings.awakeningMode === 'idle-only' && pendingAwaken) {
      pendingAwaken = false;
      vidA.loop = true;
    }

    if (activeState === 'A') {
      vidA.loop = !pendingAwaken;
      if (vidA.readyState >= 2) {
        vidA.classList.add('is-active');
        vidB.classList.remove('is-active');
      }
      if (vidA.paused && !vidA.error) {
        vidA.play().catch(err => {
          videoError = String(err?.message ?? err);
        });
      }
    } else {
      if (vidB.readyState >= 2) {
        vidB.classList.add('is-active');
        vidA.classList.remove('is-active');
      }
      if (vidB.paused && !vidB.error) {
        vidB.play().catch(err => {
          videoError = String(err?.message ?? err);
        });
      }
    }
  }

  vidA.addEventListener('ended', () => {
    if (inOfflineMode || !settings.videoMotion) return;
    if (pendingAwaken && settings.awakeningMode !== 'idle-only' && vidB.readyState >= 2) {
      pendingAwaken = false;
      activeState = 'B';
      vidB.currentTime = 0;
      vidB.classList.add('is-active');
      vidA.classList.remove('is-active');
      vidB.play().catch(() => {
        activeState = 'A';
        vidA.loop = true;
        vidA.currentTime = 0;
        vidA.classList.add('is-active');
        vidB.classList.remove('is-active');
        vidA.play().catch(() => {});
      });
    } else {
      vidA.loop = true;
      vidA.currentTime = 0;
      vidA.play().catch(() => {});
    }
  });

  vidB.addEventListener('ended', () => {
    if (inOfflineMode) return;
    activeState = 'A';
    pendingAwaken = false;
    lastAwakeningEnd = clockTime;
    vidA.loop = true;
    vidA.currentTime = 0;
    vidA.classList.add('is-active');
    vidB.classList.remove('is-active');
    if (settings.videoMotion && !document.hidden) {
      vidA.play().catch(() => {});
    }
  });

  vidA.addEventListener('loadeddata', () => applyVideoState());
  vidA.addEventListener('canplay', () => applyVideoState());
  vidB.addEventListener('loadeddata', () => {
    vidB.currentTime = 0;
  });

  async function syncVideoOffline(timestamp) {
    if (!offlineVideoSuspended) {
      offlineVideoSuspended = true;
      vidA.pause();
      vidB.pause();
      vidA.classList.remove('is-active');
      vidB.classList.remove('is-active');
    }
    if (!settings.videoMotion) {
      if (bgCanvasReady) {
        bgCanvasReady = false;
        bgCanvas.classList.remove('is-ready');
      }
      offlineFrameKey = '';
      awakeningFactor = 0;
      return false;
    }

    try {
      if (!offlineVideoA) {
        offlineVideoA = window.museOfflineVideo.create(vidA.getAttribute('src') || 'assets/state-a-loop.webm');
      }
      const speed = clamp(settings.videoSpeed, 0.5, 2);
      const t = Math.max(0, timestamp * speed);
      let sample = null;
      let clipKey = 'A';

      if (settings.awakeningMode === 'idle-only') {
        sample = await offlineVideoA.getFrameAt(t);
        awakeningFactor = 0;
      } else {
        if (!offlineVideoB) {
          offlineVideoB = window.museOfflineVideo.create(vidB.getAttribute('src') || 'assets/state-b-awakening.webm');
        }
        const stA = offlineVideoA.getState();
        const stB = offlineVideoB.getState();
        const durA = stA.duration > 0 ? stA.duration : STATE_A_DUR_FALLBACK;
        const durB = stB.duration > 0 ? stB.duration : STATE_B_DUR_FALLBACK;
        const aLoops = Math.max(1, Math.round(clamp(settings.awakeningIntervalSec, 12, 120) / durA));
        const aSpan = aLoops * durA;
        const cycle = aSpan + durB;
        const u = ((t % cycle) + cycle) % cycle;
        if (u < aSpan) {
          clipKey = 'A';
          sample = await offlineVideoA.getFrameAt(u % durA);
          awakeningFactor = 0;
        } else {
          clipKey = 'B';
          const localB = u - aSpan;
          sample = await offlineVideoB.getFrameAt(localB);
          awakeningFactor = stateBAwakeningEnvelope(localB);
        }
      }

      if (!sample || !sample.frame) {
        if (bgCanvasReady) {
          bgCanvasReady = false;
          bgCanvas.classList.remove('is-ready');
        }
        return false;
      }
      const key = `${clipKey}:${sample.index}`;
      if (offlineCanvasDirty || key !== offlineFrameKey) {
        drawOfflineVideoFrame(sample.frame);
        offlineFrameKey = key;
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
      offlineFrameKey = '';
      return false;
    }
  }

  function layoutStage() {
    const vw = window.innerWidth;
    const vh = window.innerHeight;
    const ratio = vw / Math.max(1, vh);
    const marginX = clamp(vw * 0.032, 20, 56);
    const marginY = clamp(vh * 0.05, 24, 64);

    let left, top, width, height, mode;
    if (ratio >= 1.15) {
      // Map the pitch-black left negative space from the 16:9 cover transform.
      const scale = Math.max(vw / SRC_W, vh / SRC_H);
      const drawW = SRC_W * scale;
      const drawH = SRC_H * scale;
      const offsetX = (vw - drawW) * 0.5;
      const offsetY = (vh - drawH) * 0.5;

      const desiredLeft = offsetX + 0.036 * drawW;
      const desiredRight = offsetX + 0.388 * drawW;
      const desiredTop = offsetY + 0.32 * drawH;
      const desiredBottom = offsetY + 0.885 * drawH;

      const clampedLeft = clamp(desiredLeft, marginX, vw * 0.14);
      const clampedRight = clamp(desiredRight, clampedLeft + 260, vw * 0.405);
      const clampedTop = clamp(desiredTop, marginY, vh * 0.44);
      const clampedBottom = clamp(desiredBottom, clampedTop + 220, vh - marginY);

      left = clampedLeft;
      top = clampedTop;
      width = clampedRight - clampedLeft;
      height = clampedBottom - clampedTop;
      mode = 'landscape';
    } else {
      // Compact bottom safe band for narrow or portrait windows.
      width = Math.max(220, vw - marginX * 2);
      height = clamp(vh * 0.30, 195, 310);
      left = (vw - width) * 0.5;
      top = vh - height - marginY;
      mode = 'portrait';
    }

    stageRect = {left, top, width, height, mode};
    voidStage.classList.toggle('is-portrait', mode === 'portrait');
    voidStage.style.left = `${left.toFixed(1)}px`;
    voidStage.style.top = `${top.toFixed(1)}px`;
    voidStage.style.width = `${width.toFixed(1)}px`;
    voidStage.style.height = `${height.toFixed(1)}px`;

    stageScale = clamp(Math.min(width / 580, height / 380), 0.64, 1.28);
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
      clearSpectrumParticles();
    }
    if (glowCanvas.width !== cw || glowCanvas.height !== ch) {
      glowCanvas.width = cw;
      glowCanvas.height = ch;
    }
    if (webglSpec) webglSpec.resize(cw, ch);
    atmosphere.resize(MAX_DPR);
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
    const pulse = 0.5 + 0.5 * Math.sin(t * 1.9);
    const accent = Math.pow(Math.max(0, Math.sin(t * 2.4)), 6) * 0.3;
    for (let i = 0; i < previewBands.length; i++) {
      const p = i / (previewBands.length - 1);
      const env = Math.pow(1 - p, 0.78) * (0.24 + 0.76 * Math.sin(Math.PI * Math.pow(p, 0.72)));
      const w1 = 0.5 + 0.5 * Math.sin(p * 10.2 - t * 2.0);
      const w2 = 0.5 + 0.5 * Math.sin(p * 23.0 + t * 3.1);
      previewBands[i] = clamp((0.06 + 0.27 * w1 * (0.65 + 0.35 * w2) + accent * 0.45 * (1 - p * 0.45)) * env * (0.85 + 0.24 * pulse), 0, 0.40);
    }
  }

  function sampleBandEnergy(index, total, sourceBands) {
    if (!sourceBands.length) return 0;
    const unique = settings.spectrumMirror ? Math.ceil(total / 2) : total;
    const group = settings.spectrumMirror ? Math.floor(Math.abs(index - (total - 1) / 2)) : index;
    const low = Math.floor((group * sourceBands.length) / unique);
    const high = Math.max(low + 1, Math.floor(((group + 1) * sourceBands.length) / unique));
    let peak = 0;
    for (let j = low; j < high; j++) {
      peak = Math.max(peak, Number(sourceBands[j]) || 0);
    }
    return clamp(peak * settings.gain, 0, 1);
  }

  function clearSpectrumParticles() {
    inkDrops.length = 0;
    inkSmoke.length = 0;
    specFeathers.length = 0;
    smokeEmitCarry = 0;
    featherCooldown = 0;
  }

  function drawInkHorizonBrush(targetCtx, width, axisY, alpha, awaken) {
    if (alpha <= 0.004) return;
    const pal = settings.spectrumPalette;
    const pureMono = pal === 'silver';
    const baseEdge = pal === 'crimson' ? [126, 28, 34] : [132, 138, 148];
    const baseCore = pal === 'crimson' ? [204, 48, 56] : [224, 228, 236];
    const cinnabar = [194, 38, 48];
    const coreRgb = pureMono ? baseCore : mixRgb(baseCore, cinnabar, clamp(awaken * 0.55, 0, 0.65));

    // Organic tapered sumi-e horizon brushstroke: thicker heavy belly at center, feathered brush ends.
    const halfMax = Math.max(1.2, 2.0 * dpr);
    const segs = 28;
    targetCtx.save();
    targetCtx.beginPath();
    for (let i = 0; i <= segs; i++) {
      const u = i / segs;
      const x = u * width;
      const taper = Math.pow(Math.sin(u * Math.PI), 0.72);
      const jitter = (hash1D(i * 19 + 7) - 0.5) * 0.35 * dpr * taper;
      const y = axisY - halfMax * taper + jitter;
      if (i === 0) targetCtx.moveTo(x, y);
      else targetCtx.lineTo(x, y);
    }
    for (let i = segs; i >= 0; i--) {
      const u = i / segs;
      const x = u * width;
      const taper = Math.pow(Math.sin(u * Math.PI), 0.72);
      const jitter = (hash1D(i * 31 + 13) - 0.5) * 0.35 * dpr * taper;
      const y = axisY + halfMax * 0.85 * taper + jitter;
      targetCtx.lineTo(x, y);
    }
    targetCtx.closePath();

    const grad = targetCtx.createLinearGradient(0, axisY, width, axisY);
    grad.addColorStop(0, rgba(baseEdge, 0));
    grad.addColorStop(0.14, rgba(baseEdge, alpha * 0.55));
    grad.addColorStop(0.5, rgba(coreRgb, alpha * 0.92));
    grad.addColorStop(0.86, rgba(baseEdge, alpha * 0.55));
    grad.addColorStop(1, rgba(baseEdge, 0));
    targetCtx.fillStyle = grad;
    targetCtx.fill();
    targetCtx.restore();
  }

  function drawInkPearlSprite(targetCtx, cx, cy, radius, color) {
    // Soft sumi-e ink-mist droplet with matte dark belly and crisp moonlit ash rim.
    const haloR = radius * 2.2;
    const halo = targetCtx.createRadialGradient(cx, cy, 0, cx, cy, haloR);
    halo.addColorStop(0, rgba(color, 0.34));
    halo.addColorStop(1, rgba(color, 0));
    targetCtx.fillStyle = halo;
    targetCtx.beginPath();
    targetCtx.arc(cx, cy, haloR, 0, Math.PI * 2);
    targetCtx.fill();

    const body = targetCtx.createRadialGradient(cx - radius * 0.25, cy - radius * 0.28, 0, cx, cy, radius);
    body.addColorStop(0, rgba(mixRgb(color, [246, 248, 252], 0.7), 0.96));
    body.addColorStop(0.58, rgba(color, 0.86));
    body.addColorStop(1, rgba(mixRgb(color, [30, 34, 42], 0.7), 0.28));
    targetCtx.fillStyle = body;
    targetCtx.beginPath();
    targetCtx.arc(cx, cy, radius, 0, Math.PI * 2);
    targetCtx.fill();
  }

  function ensureBarSprites(awakenBucket) {
    const awakenVal = awakenBucket / 10;
    const bKey = `ink2|${barCount}|${settings.spectrumPalette}|${settings.accentColor}|${settings.spectrumMirror ? 1 : 0}|${awakenBucket}`;
    if (barAtlasKey !== bKey) {
      barAtlasKey = bKey;
      barAtlas.width = Math.max(1, barCount);
      barAtlas.height = BAR_ATLAS_H;
      barAtlasCtx.clearRect(0, 0, barAtlas.width, BAR_ATLAS_H);
      reflectAtlas.width = Math.max(1, barCount);
      reflectAtlas.height = BAR_ATLAS_H;
      reflectAtlasCtx.clearRect(0, 0, reflectAtlas.width, BAR_ATLAS_H);

      const img = barAtlasCtx.createImageData(barAtlas.width, BAR_ATLAS_H);
      const pxData = img.data;

      for (let i = 0; i < barCount; i++) {
        const u = barCount > 1 ? i / (barCount - 1) : 0.5;
        const crestColor = samplePalette(u, awakenVal);
        const bodyColor = mixRgb(crestColor, [42, 46, 54], 0.58);
        const rootColor = mixRgb(crestColor, [18, 20, 26], 0.82);
        const dryTip = mixRgb(crestColor, [246, 248, 252], 0.62);

        // Deterministic dry-brush bristle grain per stroke column.
        const colSeed = hash1D(i * 73 + 11);
        const drySkip = hash1D(i * 137 + 29);

        for (let y = 0; y < BAR_ATLAS_H; y++) {
          // ny = 0 at base, 1 at top crest.
          const ny = 1 - y / (BAR_ATLAS_H - 1);
          const bristle = 0.74 + 0.26 * Math.sin(ny * 22.0 + colSeed * 19.0) * Math.cos(ny * 7.5 + drySkip * 11.0);
          const grain = 0.82 + 0.18 * hash1D(i * 97 + y * 13);

          let rgb;
          let a;
          if (ny > 0.84) {
            const k = (ny - 0.84) / 0.16;
            rgb = mixRgb(crestColor, dryTip, k);
            // Dry-brush feathered tip modulation.
            a = clamp((0.84 + 0.16 * k) * (0.76 + 0.24 * bristle), 0, 1);
          } else if (ny > 0.34) {
            const k = (ny - 0.34) / 0.50;
            rgb = mixRgb(bodyColor, crestColor, k);
            a = clamp((0.64 + 0.24 * k) * bristle * grain, 0.28, 0.94);
          } else {
            const k = ny / 0.34;
            rgb = mixRgb(rootColor, bodyColor, k);
            a = clamp((0.52 + 0.18 * k) * grain, 0.24, 0.82);
          }

          const idx = (y * barAtlas.width + i) * 4;
          pxData[idx] = rgb[0];
          pxData[idx + 1] = rgb[1];
          pxData[idx + 2] = rgb[2];
          pxData[idx + 3] = Math.round(a * 255);
        }

        const refColor = sampleReflectionColor(u, awakenVal);
        const refGrad = reflectAtlasCtx.createLinearGradient(0, 0, 0, BAR_ATLAS_H);
        refGrad.addColorStop(0, rgba(refColor, 0.72));
        refGrad.addColorStop(0.45, rgba(refColor, 0.34));
        refGrad.addColorStop(1, rgba(refColor, 0));
        reflectAtlasCtx.fillStyle = refGrad;
        reflectAtlasCtx.fillRect(i, 0, 1, BAR_ATLAS_H);
      }
      barAtlasCtx.putImageData(img, 0, 0);
    }

    const pKey = `inkp|${settings.spectrumPalette}|${settings.accentColor}|${settings.spectrumMirror ? 1 : 0}|${awakenBucket}`;
    if (peakAtlasKey !== pKey) {
      peakAtlasKey = pKey;
      peakInkAtlas.width = PEAK_BUCKETS * PEAK_CELL;
      peakInkAtlas.height = PEAK_CELL;
      peakInkAtlasCtx.clearRect(0, 0, peakInkAtlas.width, PEAK_CELL);
      for (let b = 0; b < PEAK_BUCKETS; b++) {
        const u = PEAK_BUCKETS > 1 ? b / (PEAK_BUCKETS - 1) : 0.5;
        const color = samplePalette(u, awakenVal);
        drawInkPearlSprite(
          peakInkAtlasCtx,
          b * PEAK_CELL + PEAK_CELL * 0.5,
          PEAK_CELL * 0.5,
          4.8,
          color
        );
      }
    }
  }

  function updateSpectrumParticles(width, height, dtSec, alpha, awaken, beat, avgEnergy, active) {
    if (!settings.spectrumParticles || !active) {
      if (inkDrops.length || inkSmoke.length || specFeathers.length) {
        clearSpectrumParticles();
      }
      return;
    }

    const padX = width * 0.026;
    const usableW = Math.max(1, width - padX * 2);
    const axisY = Math.round(height * 0.72);
    const maxUp = Math.max(14, axisY - Math.round(20 * dpr));
    const stepX = usableW / barCount;

    // 1. Emit heavy ink-mist smoke puffs drifting gently leftward across the base.
    const smokeRate = (2.8 + avgEnergy * 7.5 + beat * 5.0) * alpha;
    smokeEmitCarry += smokeRate * dtSec;
    while (smokeEmitCarry >= 1 && inkSmoke.length < MAX_INK_SMOKE) {
      smokeEmitCarry -= 1;
      const u = 0.08 + specRand() * 0.84;
      const barIdx = Math.min(barCount - 1, Math.floor(u * barCount));
      const localH = heights[barIdx] * maxUp;
      const radius = (18 + specRand() * 28) * dpr;
      inkSmoke.push({
        x: padX + u * usableW,
        y: axisY - Math.min(localH * 0.65, 22 * dpr) + (specRand() - 0.4) * 10 * dpr,
        vx: -(14 + specRand() * 22 + avgEnergy * 18) * dpr,
        vy: -(4 + specRand() * 11) * dpr,
        r0: radius * 0.65,
        r1: radius * 1.45,
        age: 0,
        life: 1.5 + specRand() * 1.4,
        shade: 56 + Math.round(specRand() * 62),
        maxAlpha: (0.13 + specRand() * 0.12) * (0.65 + avgEnergy * 0.55)
      });
    }
    if (smokeEmitCarry > 3) smokeEmitCarry = 3;

    // 2. Emit sumi-e ink splatter droplets from sharp rising frequency crests.
    let bestRise = 0;
    let bestIdx = -1;
    let spawnedDrops = 0;
    const stride = Math.max(1, Math.floor(barCount / 64));
    for (let i = 0; i < barCount; i += stride) {
      const v = heights[i];
      const rise = v - prevHeights[i];
      if (rise > bestRise) {
        bestRise = rise;
        bestIdx = i;
      }
      const trigger = rise > 0.042 || (v > 0.52 && specRand() < 0.032 * (1 + beat));
      if (trigger && spawnedDrops < 5 && inkDrops.length < MAX_INK_DROPS) {
        const u = barCount > 1 ? i / (barCount - 1) : 0.5;
        const x = padX + (i + 0.5) * stepX;
        const y = axisY - v * maxUp;
        const pal = settings.spectrumPalette;
        const allowCinnabar = pal === 'crimson' || (pal === 'crimson-silver' && (awaken > 0.15 || beat > 0.48));
        const isCinnabar = allowCinnabar && specRand() < (pal === 'crimson' ? 0.55 : (0.14 + awaken * 0.35));
        const isDarkInk = !isCinnabar && specRand() < 0.45;
        inkDrops.push({
          x: x + (specRand() - 0.5) * 6 * dpr,
          y: y - 1.5 * dpr,
          vx: -(22 + specRand() * 54) * dpr + (specRand() - 0.5) * 20 * dpr,
          vy: -(28 + rise * 165 + specRand() * 48) * dpr,
          age: 0,
          life: 0.72 + specRand() * 0.92,
          size: (1.0 + specRand() * 2.5) * dpr,
          elong: 1.25 + specRand() * 1.15,
          kind: isCinnabar ? 'cinnabar' : (isDarkInk ? 'ink' : 'chalk'),
          phase: specRand() * Math.PI * 2
        });
        spawnedDrops++;
      }
    }

    // 3. Emit occasional 1/3-scale volumetric shaded grey crow feathers on strong musical beats/climax.
    featherCooldown = Math.max(0, featherCooldown - dtSec);
    if (
      featherCooldown <= 0
      && bestIdx >= 0
      && (beat > 0.42 || bestRise > 0.13)
      && heights[bestIdx] > 0.28
      && specFeathers.length < MAX_SPEC_FEATHERS
    ) {
      featherCooldown = 0.55 + specRand() * 0.65;
      const fx = padX + (bestIdx + 0.5) * stepX;
      const fy = axisY - heights[bestIdx] * maxUp - 4 * dpr;
      specFeathers.push({
        x: fx,
        y: fy,
        vx: -(28 + specRand() * 36) * dpr,
        vy: -(14 + specRand() * 24) * dpr,
        ax: -(8 + specRand() * 12) * dpr,
        ay: -(3 + specRand() * 7) * dpr,
        age: 0,
        life: 1.35 + specRand() * 0.75,
        length: (10 + specRand() * 6.5) * dpr,
        widthRatio: 0.17 + specRand() * 0.05,
        archRatio: (0.08 + specRand() * 0.06) * (specRand() < 0.5 ? 1 : -1),
        notchTop: 0.42 + specRand() * 0.24,
        notchBot1: 0.30 + specRand() * 0.22,
        notchBot2: 0.62 + specRand() * 0.18,
        shade: 0.72 + specRand() * 0.36,
        angle: -0.4 + (specRand() - 0.5) * 1.1,
        angVel: (specRand() - 0.5) * 2.2,
        rollPhase: specRand() * Math.PI * 2,
        rollFreq: 2.2 + specRand() * 2.2,
        swayPhase: specRand() * Math.PI * 2,
        swayFreq: 2.0 + specRand() * 1.8,
        swayAmp: (10 + specRand() * 16) * dpr,
        crimsonTint: settings.spectrumPalette === 'silver' ? 0 : (awaken * 0.55)
      });
    }

    // Advance all pools strictly via Frame Clock dtSec.
    const drag = Math.pow(0.976, dtSec * 60);
    for (let i = inkSmoke.length - 1; i >= 0; i--) {
      const s = inkSmoke[i];
      s.age += dtSec;
      if (s.age >= s.life) {
        inkSmoke[i] = inkSmoke[inkSmoke.length - 1];
        inkSmoke.pop();
        continue;
      }
      s.x += s.vx * dtSec;
      s.y += s.vy * dtSec;
    }

    for (let i = inkDrops.length - 1; i >= 0; i--) {
      const d = inkDrops[i];
      d.age += dtSec;
      if (d.age >= d.life) {
        inkDrops[i] = inkDrops[inkDrops.length - 1];
        inkDrops.pop();
        continue;
      }
      const curl = Math.sin(d.age * 4.5 + d.phase) * 14 * dpr;
      d.vx = (d.vx - 16 * dpr * dtSec) * drag;
      d.vy = (d.vy + (18 * dpr + curl) * dtSec) * drag;
      d.x += d.vx * dtSec;
      d.y += d.vy * dtSec;
    }

    const fDrag = Math.pow(0.988, dtSec * 60);
    for (let i = specFeathers.length - 1; i >= 0; i--) {
      const f = specFeathers[i];
      f.age += dtSec;
      if (f.age >= f.life) {
        specFeathers[i] = specFeathers[specFeathers.length - 1];
        specFeathers.pop();
        continue;
      }
      const sway = Math.sin(f.age * f.swayFreq + f.swayPhase) * f.swayAmp;
      f.vx = (f.vx + f.ax * dtSec) * fDrag;
      f.vy = (f.vy + (f.ay + sway) * dtSec) * fDrag;
      f.x += f.vx * dtSec;
      f.y += f.vy * dtSec;
      f.angle += (f.angVel + Math.cos(f.age * f.swayFreq + f.swayPhase) * 0.5) * dtSec;
    }
  }

  function drawInkSmokeLayer(targetCtx, alpha) {
    if (!settings.spectrumParticles || !inkSmoke.length) return;
    targetCtx.save();
    for (let i = 0; i < inkSmoke.length; i++) {
      const s = inkSmoke[i];
      const t = s.age / s.life;
      const env = smoothstep(0, 0.22, t) * Math.pow(1 - t, 1.35);
      const a = s.maxAlpha * env * alpha;
      if (a < 0.004) continue;
      const r = s.r0 + (s.r1 - s.r0) * t;
      const grad = targetCtx.createRadialGradient(s.x, s.y, 0, s.x, s.y, r);
      grad.addColorStop(0, `rgba(${s.shade},${s.shade + 3},${s.shade + 8},${a.toFixed(4)})`);
      grad.addColorStop(0.55, `rgba(${Math.round(s.shade * 0.55)},${Math.round(s.shade * 0.58)},${Math.round(s.shade * 0.64)},${(a * 0.48).toFixed(4)})`);
      grad.addColorStop(1, 'rgba(0,0,0,0)');
      targetCtx.fillStyle = grad;
      targetCtx.beginPath();
      targetCtx.ellipse(s.x, s.y, r * 1.45, r * 0.72, -0.08, 0, Math.PI * 2);
      targetCtx.fill();
    }
    targetCtx.restore();
  }

  function drawInkForegroundParticles(targetCtx, alpha, awaken) {
    if (!settings.spectrumParticles) return;

    // 1. Sumi-e ink splatter droplets and chalk flecks.
    for (let i = 0; i < inkDrops.length; i++) {
      const d = inkDrops[i];
      const t = d.age / d.life;
      const a = clamp(smoothstep(0, 0.08, t) * Math.pow(1 - t, 1.3) * alpha, 0, 0.94);
      if (a < 0.02) continue;
      const rad = Math.max(0.65 * dpr, d.size * (1 - t * 0.45));
      const ang = Math.atan2(d.vy, d.vx);

      targetCtx.save();
      targetCtx.translate(d.x, d.y);
      targetCtx.rotate(ang);
      if (d.kind === 'cinnabar') {
        const halo = targetCtx.createRadialGradient(0, 0, 0, 0, 0, rad * 2.8);
        halo.addColorStop(0, `rgba(216, 46, 56, ${(a * 0.48).toFixed(3)})`);
        halo.addColorStop(1, 'rgba(216, 46, 56, 0)');
        targetCtx.fillStyle = halo;
        targetCtx.beginPath();
        targetCtx.arc(0, 0, rad * 2.8, 0, Math.PI * 2);
        targetCtx.fill();
        targetCtx.fillStyle = `rgba(236, 98, 92, ${(a * 0.92).toFixed(3)})`;
      } else if (d.kind === 'ink') {
        // Volumetric grey-charcoal ink droplet with soft silver-grey edge.
        const g = targetCtx.createRadialGradient(-rad * 0.25, -rad * 0.25, 0, 0, 0, rad * 1.2);
        g.addColorStop(0, `rgba(176, 184, 196, ${(a * 0.88).toFixed(3)})`);
        g.addColorStop(0.65, `rgba(68, 74, 84, ${(a * 0.92).toFixed(3)})`);
        g.addColorStop(1, `rgba(24, 26, 32, ${(a * 0.55).toFixed(3)})`);
        targetCtx.fillStyle = g;
      } else {
        targetCtx.fillStyle = `rgba(232, 236, 244, ${(a * 0.82).toFixed(3)})`;
      }
      targetCtx.beginPath();
      targetCtx.ellipse(0, 0, rad * d.elong, rad * 0.72, 0, 0, Math.PI * 2);
      targetCtx.fill();
      targetCtx.restore();
    }

    // 2. Micro shaded grey crow feathers lifted by strong musical beats.
    const drawFeather = window.museItachiDissolve?.drawShadedGreyFeather;
    if (drawFeather && specFeathers.length) {
      for (let i = 0; i < specFeathers.length; i++) {
        const f = specFeathers[i];
        const t = f.age / f.life;
        const a = clamp(smoothstep(0, 0.14, t) * Math.pow(1 - t, 1.15) * alpha, 0, 0.92);
        if (a < 0.02) continue;
        drawFeather(targetCtx, f, a, awaken, dpr);
      }
    }
  }

  function buildContourPoints(padX, usableW, axisY, maxUp, sampleCount, scaleMul) {
    const pts = [];
    for (let i = 0; i < sampleCount; i++) {
      const u = i / (sampleCount - 1);
      const srcIdx = u * (barCount - 1);
      const lo = Math.floor(srcIdx);
      const hi = Math.min(barCount - 1, lo + 1);
      const frac = srcIdx - lo;
      const v0 = heights[Math.max(0, lo - 1)];
      const v1 = heights[lo];
      const v2 = heights[hi];
      const v3 = heights[Math.min(barCount - 1, hi + 1)];
      const smooth = v0 * 0.16 + (v1 + (v2 - v1) * frac) * 0.68 + v3 * 0.16;
      const edge = Math.min(1, Math.min(u, 1 - u) * 7.5);
      const eased = smooth * (0.28 + 0.72 * edge);
      pts.push({x: padX + u * usableW, y: axisY - eased * maxUp * scaleMul, val: eased});
    }
    return pts;
  }

  function drawInkWashMountain(targetCtx, padX, usableW, axisY, maxUp, alpha, awaken) {
    const bleedPts = buildContourPoints(padX, usableW, axisY, maxUp, 84, 1.13);
    const bodyPts = buildContourPoints(padX, usableW, axisY, maxUp, 84, 0.98);
    const crestRgb = samplePalette(0.5, awaken);

    // Outer wet rice-paper ink diffusion aura.
    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, bleedPts);
    targetCtx.lineTo(bleedPts[bleedPts.length - 1].x, axisY);
    targetCtx.lineTo(bleedPts[0].x, axisY);
    targetCtx.closePath();
    const bleedGrad = targetCtx.createLinearGradient(0, axisY - maxUp * 1.13, 0, axisY);
    bleedGrad.addColorStop(0, rgba(crestRgb, alpha * 0.24));
    bleedGrad.addColorStop(0.55, rgba([92, 98, 108], alpha * 0.14));
    bleedGrad.addColorStop(1, 'rgba(0, 0, 0, 0)');
    targetCtx.fillStyle = bleedGrad;
    targetCtx.fill();
    targetCtx.restore();

    // Heavy matte charcoal-slate ink mountain core mass.
    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, bodyPts);
    targetCtx.lineTo(bodyPts[bodyPts.length - 1].x, axisY);
    targetCtx.lineTo(bodyPts[0].x, axisY);
    targetCtx.closePath();
    const massGrad = targetCtx.createLinearGradient(0, axisY - maxUp, 0, axisY);
    massGrad.addColorStop(0, rgba(crestRgb, alpha * 0.34));
    massGrad.addColorStop(0.32, rgba([68, 72, 82], alpha * 0.62));
    massGrad.addColorStop(0.76, rgba([26, 28, 34], alpha * 0.80));
    massGrad.addColorStop(1, rgba([10, 12, 16], alpha * 0.88));
    targetCtx.fillStyle = massGrad;
    targetCtx.fill();
    targetCtx.restore();

    // Secondary foreground dark sumi-e ridge layer (layered mountain depth).
    const nearPts = buildContourPoints(padX, usableW, axisY, maxUp, 64, 0.58);
    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, nearPts);
    targetCtx.lineTo(nearPts[nearPts.length - 1].x, axisY);
    targetCtx.lineTo(nearPts[0].x, axisY);
    targetCtx.closePath();
    const nearGrad = targetCtx.createLinearGradient(0, axisY - maxUp * 0.6, 0, axisY);
    nearGrad.addColorStop(0, rgba([132, 138, 148], alpha * 0.22));
    nearGrad.addColorStop(0.35, rgba([30, 33, 40], alpha * 0.66));
    nearGrad.addColorStop(1, rgba([6, 7, 10], alpha * 0.86));
    targetCtx.fillStyle = nearGrad;
    targetCtx.fill();
    targetCtx.restore();

    return bodyPts;
  }

  function drawCalligraphicCrest(targetCtx, pts, alpha, awaken) {
    if (pts.length < 3) return;
    const pal = settings.spectrumPalette;
    const pureMono = pal === 'silver';
    const coreRgb = pureMono ? [238, 240, 244] : mixRgb([238, 240, 244], [216, 52, 62], clamp(awaken * 0.45, 0, 0.52));

    // Variable-pressure dry-brush crest ridge: bold stroke where music surges, hairline taper in valleys.
    targetCtx.save();
    targetCtx.lineCap = 'round';
    targetCtx.lineJoin = 'round';
    for (let i = 1; i < pts.length; i++) {
      const p0 = pts[i - 1];
      const p1 = pts[i];
      const e = (p0.val + p1.val) * 0.5;
      if (e < 0.012) continue;
      const u = i / (pts.length - 1);
      const edge = Math.min(1, Math.min(u, 1 - u) * 7.5);
      targetCtx.strokeStyle = rgba(coreRgb, alpha * clamp(0.28 + e * 0.72, 0, 0.94) * (0.25 + 0.75 * edge));
      targetCtx.lineWidth = Math.max(0.75 * dpr, (0.85 + e * 2.15) * dpr);
      targetCtx.beginPath();
      targetCtx.moveTo(p0.x, p0.y);
      targetCtx.lineTo(p1.x, p1.y);
      targetCtx.stroke();
    }
    targetCtx.restore();
  }

  function drawHairlineBars(targetCtx, width, height, alpha, awaken, beat, timeSec) {
    const padX = width * 0.026;
    const usableW = Math.max(1, width - padX * 2);
    const axisY = Math.round(height * 0.72);
    const maxUp = Math.max(14, axisY - Math.round(20 * dpr));
    const maxDown = Math.max(8, height - axisY - Math.round(6 * dpr));
    const step = usableW / barCount;
    const barW = clamp(step * 0.56, 1.15 * dpr, 2.75 * dpr);
    const inkSurge = clamp(awaken * 0.85 + beat * 0.18, 0, 1);

    ensureBarSprites(Math.round(inkSurge * 10));

    // 1. Background drifting ink-mist wisps & heavy ink-wash mountain body.
    drawInkSmokeLayer(targetCtx, alpha);
    const crestPts = drawInkWashMountain(targetCtx, padX, usableW, axisY, maxUp, alpha, inkSurge);

    // 2. Dense 256-bar dry-brush sumi-e vertical strokes + inkstone pool reflection.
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
        const upH = Math.max(2.2 * dpr, value * maxUp);
        targetCtx.globalAlpha = localAlpha * 0.90;
        targetCtx.drawImage(barAtlas, i, 0, 1, BAR_ATLAS_H, x - barW * 0.5, axisY - upH, barW, upH);

        // Ink-pool mirror reflection with horizontal ripple drift.
        const ripple = 0.76 + 0.24 * Math.sin(u * 20.0 - timeSec * 2.4);
        const downH = Math.max(1.5 * dpr, Math.min(maxDown, value * maxDown * 0.94));
        targetCtx.globalAlpha = localAlpha * 0.64 * ripple;
        targetCtx.drawImage(reflectAtlas, i, 0, 1, BAR_ATLAS_H, x - barW * 0.55, axisY + 1.0 * dpr, barW * 1.1, downH);
      }

      if (peakVal > value + 0.015 && peakVal > 0.022) {
        const lift = clamp((peakVal - value) * 9, 0, 3.0) * dpr;
        const py = axisY - peakVal * maxUp - 2.6 * dpr - lift * 0.35;
        const pearlSize = clamp(step * 1.15, 3.2 * dpr, 6.4 * dpr) * (0.72 + 0.45 * peakVal);
        const pearlAlpha = localAlpha * clamp((peakVal - 0.02) * 2.2, 0, 0.85);
        const bucket = Math.min(PEAK_BUCKETS - 1, Math.floor(u * (PEAK_BUCKETS - 1) + 0.5));
        targetCtx.globalAlpha = pearlAlpha;
        targetCtx.drawImage(
          peakInkAtlas,
          bucket * PEAK_CELL,
          0,
          PEAK_CELL,
          PEAK_CELL,
          x - pearlSize * 0.5,
          py - pearlSize * 0.5,
          pearlSize,
          pearlSize
        );
      }
    }
    targetCtx.globalAlpha = prevAlpha;

    // 3. Bold calligraphic dry-brush crest stroke & organic ink horizon brush.
    drawCalligraphicCrest(targetCtx, crestPts, alpha, inkSurge);
    drawInkHorizonBrush(targetCtx, width, axisY, alpha * 0.88, inkSurge);

    // 4. Foreground ink splatter droplets & micro shaded grey crow feathers.
    drawInkForegroundParticles(targetCtx, alpha, inkSurge);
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

  function drawRibbon(targetCtx, width, height, alpha, awaken, beat) {
    const padX = width * 0.026;
    const usableW = Math.max(1, width - padX * 2);
    const axisY = Math.round(height * 0.72);
    const maxUp = Math.max(14, axisY - Math.round(20 * dpr));
    const maxDown = Math.max(8, height - axisY - Math.round(6 * dpr));
    const inkSurge = clamp(awaken * 0.85 + beat * 0.18, 0, 1);

    drawInkSmokeLayer(targetCtx, alpha);
    const crestPts = drawInkWashMountain(targetCtx, padX, usableW, axisY, maxUp, alpha, inkSurge);

    const lowerPts = [];
    for (let i = 0; i < crestPts.length; i++) {
      lowerPts.push({x: crestPts[i].x, y: axisY + crestPts[i].val * maxDown * 0.78});
    }

    targetCtx.save();
    targetCtx.beginPath();
    traceSmoothPath(targetCtx, lowerPts);
    targetCtx.lineTo(lowerPts[lowerPts.length - 1].x, axisY);
    targetCtx.lineTo(lowerPts[0].x, axisY);
    targetCtx.closePath();
    const refGrad = targetCtx.createLinearGradient(0, axisY, 0, axisY + maxDown);
    refGrad.addColorStop(0, rgba(sampleReflectionColor(0.5, inkSurge), alpha * 0.54));
    refGrad.addColorStop(1, 'rgba(0, 0, 0, 0)');
    targetCtx.fillStyle = refGrad;
    targetCtx.fill();
    targetCtx.restore();

    drawCalligraphicCrest(targetCtx, crestPts, alpha, inkSurge);
    drawInkHorizonBrush(targetCtx, width, axisY, alpha * 0.84, inkSurge);
    drawInkForegroundParticles(targetCtx, alpha, inkSurge);
  }

  function quoteCssFont(name) {
    return `"${String(name).replace(/\\/g, '\\\\').replace(/"/g, '\\"')}"`;
  }

  function layoutClockSvg() {
    if (!clockHoursEl || !clockMinutesEl || !clockColonTopEl || !clockColonBotEl) return;
    const rootStyle = document.documentElement.style;
    const customClock = Boolean(settings.clockFont);
    if (customClock) {
      rootStyle.setProperty('--clock-num-size', '156px');
    } else {
      rootStyle.removeProperty('--clock-num-size');
    }

    let hLen = typeof clockHoursEl.getComputedTextLength === 'function' ? clockHoursEl.getComputedTextLength() : 0;
    let mLen = typeof clockMinutesEl.getComputedTextLength === 'function' ? clockMinutesEl.getComputedTextLength() : 0;
    if (hLen <= 10) return;

    if (customClock && mLen > 10) {
      const totalW = 2 + hLen + 32 + mLen;
      if (totalW > 420) {
        const fitted = Math.max(88, Math.floor(156 * (420 / totalW)));
        rootStyle.setProperty('--clock-num-size', `${fitted}px`);
        hLen = clockHoursEl.getComputedTextLength();
        mLen = clockMinutesEl.getComputedTextLength();
      }
    }

    const colonX = Math.round(2 + hLen + 10);
    const minX = colonX + 22;
    clockColonTopEl.setAttribute('x', String(colonX));
    clockColonBotEl.setAttribute('x', String(colonX));
    clockMinutesEl.setAttribute('x', String(minX));
    if (typeof clockHoursEl.getBBox === 'function') {
      const bbox = clockHoursEl.getBBox();
      if (bbox.height > 20) {
        const midY = bbox.y + bbox.height * 0.50;
        const spread = Math.round(bbox.height * 0.16);
        clockColonTopEl.setAttribute('y', String(Math.round(midY - spread - 6)));
        clockColonBotEl.setAttribute('y', String(Math.round(midY + spread - 6)));
      }
    }
    if (clockRuleEl && mLen > 10) {
      const ruleW = Math.round(clamp(minX + mLen + 24, 300, 456));
      clockRuleEl.setAttribute('width', String(ruleW));
    }
  }

  function applyFontSettings() {
    const rootStyle = document.documentElement.style;
    const lyricFont = settings.lyricFont || '';
    const clockFont = settings.clockFont || '';

    if (lyricFont) {
      const q = quoteCssFont(lyricFont);
      rootStyle.setProperty('--font-display', `${q}, "Noto Serif SC", "Source Han Serif SC", "Songti SC", Georgia, serif`);
      rootStyle.setProperty('--font-meta', `${q}, "Noto Serif SC", "Source Han Serif SC", "Songti SC", serif`);
    } else {
      rootStyle.removeProperty('--font-display');
      rootStyle.removeProperty('--font-meta');
    }

    if (clockFont) {
      const q = quoteCssFont(clockFont);
      rootStyle.setProperty('--clock-num-font', `${q}, "MuseBebasNeue", "Bahnschrift Condensed", sans-serif`);
      rootStyle.setProperty('--clock-num-tracking', '6px');
      rootStyle.setProperty('--clock-date-font', `${q}, "Bahnschrift Condensed", "Microsoft YaHei UI", sans-serif`);
      rootStyle.setProperty('--clock-date-tracking', '5.2px');
      rootStyle.setProperty('--clock-sub-font', `${q}, "Bahnschrift Condensed", "Segoe UI", sans-serif`);
      rootStyle.setProperty('--clock-sub-tracking', '6px');
    } else {
      rootStyle.removeProperty('--clock-num-font');
      rootStyle.removeProperty('--clock-num-size');
      rootStyle.removeProperty('--clock-num-tracking');
      rootStyle.removeProperty('--clock-date-font');
      rootStyle.removeProperty('--clock-date-tracking');
      rootStyle.removeProperty('--clock-sub-font');
      rootStyle.removeProperty('--clock-sub-tracking');
    }

    media.fitSingleLine();
    layoutClockSvg();
    requestAnimationFrame(() => {
      media.fitSingleLine();
      layoutClockSvg();
    });
  }

  function updateIdleClock(noSongPlaying, dtSec) {
    const target = Boolean(settings.showIdleClock && noSongPlaying && !inOfflineMode) ? 1 : 0;
    const stepAlpha = dtSec > 0 ? clamp(dtSec / 0.55, 0, 1) : 1;
    clockOpacity = target > clockOpacity ? Math.min(1, clockOpacity + stepAlpha) : Math.max(0, clockOpacity - stepAlpha);
    const visible = clockOpacity > 0.004;
    const becameVisible = visible && !clockVisiblePrev;
    clockVisiblePrev = visible;
    idleClockEl.classList.toggle('is-visible', visible);
    idleClockEl.classList.toggle('is-hidden', !visible);
    idleClockEl.style.opacity = clockOpacity.toFixed(4);
    if (!visible) return target !== clockOpacity;
    const now = new Date();
    const y = now.getFullYear();
    const mo = now.getMonth() + 1;
    const d = now.getDate();
    const h = now.getHours();
    const mi = now.getMinutes();
    const clockKey = `${y}-${mo}-${d}-${h}-${mi}`;
    if (clockKey !== lastClockKey || becameVisible) {
      lastClockKey = clockKey;
      clockHoursEl.textContent = String(h).padStart(2, '0');
      clockMinutesEl.textContent = String(mi).padStart(2, '0');
      const weekdaysZh = ['星期日', '星期一', '星期二', '星期三', '星期四', '星期五', '星期六'];
      const weekdaysEn = ['SUNDAY', 'MONDAY', 'TUESDAY', 'WEDNESDAY', 'THURSDAY', 'FRIDAY', 'SATURDAY'];
      const monthsEn = ['JANUARY', 'FEBRUARY', 'MARCH', 'APRIL', 'MAY', 'JUNE', 'JULY', 'AUGUST', 'SEPTEMBER', 'OCTOBER', 'NOVEMBER', 'DECEMBER'];
      const dateStr = `${y} . ${String(mo).padStart(2, '0')} . ${String(d).padStart(2, '0')}`;
      clockDateEl.textContent = `${dateStr}   ·   ${weekdaysZh[now.getDay()]}`;
      if (clockSubEl) {
        clockSubEl.textContent = `${weekdaysEn[now.getDay()]}   //   ${monthsEn[now.getMonth()]}`;
      }
      layoutClockSvg();
    }
    return Math.abs(target - clockOpacity) > 0.002;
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
      if (activeState === 'B') {
        awakeningFactor = stateBAwakeningEnvelope(vidB.currentTime || 0);
      } else {
        awakeningFactor = 0;
        if (settings.awakeningMode === 'hybrid' || settings.awakeningMode === 'periodic') {
          if (clockTime - lastAwakeningEnd >= settings.awakeningIntervalSec) {
            armAwakening(settings.awakeningIntervalSec);
          }
        }
      }
      applyVideoState();
    }

    const syntheticActive = preview && !previewSilent && !previewPaused;
    let currentBeat = 0;
    let currentOnset = 0;
    if (syntheticActive) {
      fillPreviewBands(timestamp);
      bands = previewBands;
      currentBeat = Math.pow(Math.max(0, Math.sin(timestamp * 2.4)), 8);
      currentOnset = Math.pow(Math.max(0, Math.sin(timestamp * 4.8 + 0.3)), 12) * 0.8;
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
    let maxHeight = 0;
    let maxInput = 0;
    let energySum = 0;

    for (let i = 0; i < barCount; i++) {
      prevHeights[i] = heights[i];
      const target = liveAudio && settings.showSpectrum ? sampleBandEnergy(i, barCount, bands) : 0;
      const rawEnergy = liveAudio ? sampleBandEnergy(i, barCount, bands) : 0;
      energySum += rawEnergy;
      if (target > maxInput) maxInput = target;
      let nextVal = Math.max(target, heights[i] * decay);
      if (nextVal < 0.0012 && target === 0) nextVal = 0;
      heights[i] = nextVal;
      if (nextVal > maxHeight) maxHeight = nextVal;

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

    const avgEnergy = clamp((energySum / barCount) * 1.65, 0, 1);

    // Trigger awakening on strong sustained audio climax in hybrid mode.
    if (!offline && settings.awakeningMode === 'hybrid' && settings.awakeningAudioTrigger && liveAudio) {
      if (avgEnergy > 0.52 && (currentBeat > 0.55 || currentOnset > 0.55)) {
        highEnergyHold += dtSec;
        if (highEnergyHold > 0.35) {
          armAwakening(16);
          highEnergyHold = 0;
        }
      } else {
        highEnergyHold = Math.max(0, highEnergyHold - dtSec * 0.8);
      }
    }

    const awakenCss = awakeningFactor.toFixed(3);
    if (!warmup && awakenCss !== lastAwakenCss) {
      lastAwakenCss = awakenCss;
      document.documentElement.style.setProperty('--awaken', awakenCss);
    }

    atmosphere.draw(timestamp, settings, {energy: liveAudio ? avgEnergy : 0}, awakeningFactor, warmup);

    const hasEnergy = settings.showSpectrum && (maxInput > 0.004 || maxHeight > 0.004);
    media.setAudioActive(liveAudio && (maxInput > 0.004 || avgEnergy > 0.008));
    const mediaMoving = media.step(timestamp, dtSec);
    const dissolveMoving = settings.lyricDissolve ? dissolve.draw(dt, awakeningFactor, warmup) : false;
    const mState = media.getState();

    if (hasEnergy) {
      presence = Math.min(1, presence + dt / 260);
    } else {
      presence = Math.max(0, presence - dt / 720);
    }

    const w = canvas.width;
    const h = canvas.height;
    const useWebGL = isWebGLStyle(settings.spectrumStyle);
    if (!useWebGL) {
      updateSpectrumParticles(
        w,
        h,
        dtSec,
        presence,
        awakeningFactor,
        currentBeat,
        liveAudio ? avgEnergy : 0,
        presence > 0.002 && settings.showSpectrum
      );
    } else if (inkDrops.length || inkSmoke.length || specFeathers.length) {
      clearSpectrumParticles();
    }

    const noSongPlaying = !mState.sessionActive && !mState.visible && mState.zoneOpacity < 0.08 && !dissolveMoving && (!settings.showSpectrum || presence < 0.04);
    const silentIdle = !mState.visible && presence < 0.02 && !dissolveMoving;
    voidStage.classList.toggle('is-idle', silentIdle);
    const clockMoving = updateIdleClock(noSongPlaying, dtSec);

    if (!warmup) {
      ctx.clearRect(0, 0, w, h);

      if (presence > 0.002 && settings.showSpectrum) {
        let drawnByWebGL = false;
        if (useWebGL) {
          drawnByWebGL = webglSpec.render(settings.spectrumStyle, {
            heights,
            peaks,
            prevHeights,
            barCount,
            timeSec: timestamp,
            presence,
            awaken: awakeningFactor,
            beat: currentBeat,
            energy: liveAudio ? avgEnergy : 0,
            glowStrength: settings.glowStrength,
            mirror: settings.spectrumMirror,
            paletteIndex: paletteIndex(settings.spectrumPalette),
            particles: settings.spectrumParticles,
            accentRgb: hexToRgb(settings.accentColor)
          });
        }

        if (drawnByWebGL) {
          framesDrawn++;
        } else {
          if (webglSpec) webglSpec.clear();
          glowCtx.clearRect(0, 0, w, h);
          if (settings.spectrumStyle === 'ribbon') {
            drawRibbon(glowCtx, w, h, presence, awakeningFactor, currentBeat);
          } else {
            drawHairlineBars(glowCtx, w, h, presence, awakeningFactor, currentBeat, timestamp);
          }

          if (settings.glowStrength > 0.01) {
            ctx.save();
            ctx.globalCompositeOperation = 'lighter';
            ctx.filter = `blur(${(4.5 * dpr).toFixed(2)}px)`;
            ctx.globalAlpha = clamp(settings.glowStrength * 0.34, 0, 0.56);
            ctx.drawImage(glowCanvas, 0, 0);
            ctx.filter = 'none';
            ctx.restore();
          }
          ctx.drawImage(glowCanvas, 0, 0);
          framesDrawn++;
        }
      } else if (webglSpec) {
        webglSpec.clear();
      }
    }

    const stillMoving = settings.showAtmosphere || settings.videoMotion || mediaMoving || dissolveMoving || clockMoving || syntheticActive || presence > 0.002 || maxHeight > 0.001;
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
      heights.fill(0);
      prevHeights.fill(0);
      peaks.fill(0);
      peakVel.fill(0);
      clearSpectrumParticles();
    }
    bands = data.bands;
    beatPulse = Math.max(beatPulse, clamp(Number(data.beatPulse) || 0, 0, 1));
    onsetPulse = Math.max(onsetPulse, clamp(Number(data.onsetPulse) || 0, 0, 1));
    audioPendingStamp = true;
    if (preview) schedulePreview();
  }

  function updateSettings(values) {
    const prevMirror = settings.spectrumMirror;
    window.museItachiSettings.merge(settings, values);
    const nextCount = clamp(Math.round(settings.barCount), 40, 256);
    if (nextCount !== barCount) {
      barCount = nextCount;
      heights = new Float64Array(barCount);
      prevHeights = new Float64Array(barCount);
      peaks = new Float64Array(barCount);
      peakVel = new Float64Array(barCount);
      clearSpectrumParticles();
    } else if (prevMirror !== settings.spectrumMirror) {
      heights.fill(0);
      prevHeights.fill(0);
      peaks.fill(0);
      peakVel.fill(0);
      clearSpectrumParticles();
    }
    const rootStyle = document.documentElement.style;
    rootStyle.setProperty('--video-brightness', String(settings.videoBrightness));
    rootStyle.setProperty('--vignette-alpha', String(settings.vignette));
    rootStyle.setProperty('--lyric-scale', String(settings.lyricScale));
    applyFontSettings();
    if (!settings.showAtmosphere) atmosphere.clear();
    if (!settings.lyricDissolve) dissolve.clear();
    if (!settings.spectrumParticles || !settings.showSpectrum) clearSpectrumParticles();
    if (!settings.showSpectrum && webglSpec) webglSpec.clear();
    applyVideoState();
    media.setSettings(settings);
    if (preview) schedulePreview();
  }

  window.addEventListener('resize', () => layoutStage());
  document.fonts?.ready?.then(() => {
    media.fitSingleLine();
    layoutClockSvg();
  });
  document.addEventListener('visibilitychange', () => {
    applyVideoState();
    if (!document.hidden && preview) {
      previewLastTime = null;
      schedulePreview();
    }
  });
  window.addEventListener('pagehide', () => disposeOfflineVideos());

  if (preview) {
    window.addEventListener('keydown', e => {
      if (e.key === 'b' || e.key === 'B') {
        armAwakening(0);
      }
    });
  }

  window.museItachiDebug = Object.freeze({
    triggerAwakening() {
      return armAwakening(0);
    },
    state() {
      return {
        activeState,
        pendingAwaken,
        awakeningFactor: Number(awakeningFactor.toFixed(3)),
        videoA: {readyState: vidA.readyState, width: vidA.videoWidth, height: vidA.videoHeight, currentTime: vidA.currentTime, paused: vidA.paused},
        videoB: {readyState: vidB.readyState, width: vidB.videoWidth, height: vidB.videoHeight, currentTime: vidB.currentTime, paused: vidB.paused},
        posterLoaded: poster.complete && poster.naturalWidth > 0,
        settings: {...settings},
        media: media.getState(),
        dissolve: dissolve.state(),
        spectrum: {
          presence,
          framesDrawn,
          canvasWidth: canvas.width,
          canvasHeight: canvas.height,
          inkDrops: inkDrops.length,
          inkSmoke: inkSmoke.length,
          specFeathers: specFeathers.length,
          webgl: webglSpec ? webglSpec.state() : null
        },
        stageRect: {...stageRect},
        videoError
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
          if (inOfflineMode) disposeOfflineVideos();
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
    updateSettings(window.museItachiSettings.fromQuery(location.search));
    layoutStage();
    media.startPreview({
      silent: previewSilent,
      empty: previewEmpty,
      paused: previewPaused,
      instrumental: previewInstrumental
    });
    schedulePreview();
  }
})();
