(() => {
  'use strict';

  const SRC_W = 3840;
  const SRC_H = 2160;
  const MAX_DPR = 1.5;
  const SPEC_BINS = 256;
  const MAX_HALOS = 4;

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
  const shaderCanvas = document.querySelector('#sky-shader');
  const skyStage = document.querySelector('#sky-stage');

  const settings = {...window.museSummerSettings.defaults};
  const skyShader = window.museSummerShader.createSkyShader(shaderCanvas);
  const media = window.museSummerMedia.createController(settings);

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));
  const softCeiling = (value, knee = 0.68) => {
    if (value <= 0) return 0;
    if (value <= knee) return value;
    const head = 1 - knee;
    const over = (value - knee) / head;
    return knee + head * (over / (1 + over));
  };

  const heights = new Float64Array(SPEC_BINS);
  const previewBands = new Float32Array(SPEC_BINS);

  const halos = [];
  let haloCooldown = 0;
  let haloSeedCounter = 0;
  let prevAvgEnergy = 0;
  let gustPhase = 0;
  let gustStrength = 0;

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
  let allowRealtimeVideo = false;
  let videoError = '';
  let offlineVideo = null;
  let offlineFrameIndex = -1;
  let offlineCanvasDirty = true;
  let offlineVideoSuspended = false;
  let bgCanvasReady = false;
  let framesDrawn = 0;
  let offlineQueue = Promise.resolve();
  let stageScale = 1;
  let stageRect = {left: 0, top: 0, width: 0, height: 0, mode: 'landscape'};
  let stageNorm = {left: 0.02, top: 0.39, width: 0.38, height: 0.35};
  let sunPos = {x: 0.745, y: 0.04};

  function hexToRgb(hex) {
    const clean = hex.replace('#', '');
    const value = parseInt(clean, 16);
    return [(value >> 16) & 255, (value >> 8) & 255, value & 255];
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
    bgCtx.drawImage(frame, sx, sy, sw, sh, 0, 0, cw, ch);
    offlineCanvasDirty = false;
  }

  function disposeOfflineVideo() {
    if (offlineVideo) {
      if (typeof offlineVideo.dispose === 'function') offlineVideo.dispose();
      else if (typeof offlineVideo.close === 'function') offlineVideo.close();
      offlineVideo = null;
    }
    offlineFrameIndex = -1;
    offlineCanvasDirty = true;
    if (bgCanvasReady) {
      bgCanvasReady = false;
      bgCanvas.classList.remove('is-ready');
    }
    if (offlineVideoSuspended) {
      offlineVideoSuspended = false;
      video.loop = true;
      applyVideoState();
    }
  }

  function applyVideoState(nowSec = clockTime) {
    if (inOfflineMode) return;
    const rate = clamp(settings.videoSpeed, 0.25, 2.5);
    if (Math.abs(video.playbackRate - rate) > 0.001) {
      video.playbackRate = rate;
    }
    if (!video.muted) video.muted = true;
    if (!video.defaultMuted) video.defaultMuted = true;
    if (!video.loop) video.loop = true;
    if (!settings.videoMotion || document.hidden || (!preview && !allowRealtimeVideo)) {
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
        offlineVideo = window.museOfflineVideo.create(video.getAttribute('src') || 'assets/summer-breeze-loop.webm');
      }
      const speed = clamp(settings.videoSpeed, 0.25, 2.5);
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
    video.playbackRate = clamp(settings.videoSpeed, 0.25, 2.5);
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
    const marginX = clamp(vw * 0.022, 16, 56);
    const marginY = clamp(vh * 0.04, 20, 56);

    const coverScale = Math.max(vw / SRC_W, vh / SRC_H);
    const drawW = SRC_W * coverScale;
    const drawH = SRC_H * coverScale;
    const focalX = ratio < 1.15 ? 0.73 : 0.5;
    const focalY = ratio < 1.15 ? 0.48 : 0.5;
    const offsetX = (vw - drawW) * focalX;
    const offsetY = (vh - drawH) * focalY;

    // Track exact normalized screen coordinates of the midday sun behind the girl's crown
    sunPos = {
      x: clamp((offsetX + 0.745 * drawW) / Math.max(1, vw), 0.15, 0.98),
      y: clamp((offsetY + 0.035 * drawH) / Math.max(1, vh), -0.15, 0.45)
    };

    let left, top, width, height, mode;
    if (ratio >= 1.15) {
      const desiredLeft = offsetX + 0.018 * drawW;
      const desiredRight = offsetX + 0.402 * drawW;
      const desiredTop = offsetY + 0.392 * drawH;
      const desiredBottom = offsetY + 0.742 * drawH;

      const clampedLeft = clamp(desiredLeft, marginX, vw * 0.14);
      const clampedRight = clamp(desiredRight, clampedLeft + 340, vw * 0.46);
      const clampedTop = clamp(desiredTop, vh * 0.34, vh - 260);
      const clampedBottom = clamp(desiredBottom, clampedTop + 230, vh - marginY);

      left = clampedLeft;
      top = clampedTop;
      width = clampedRight - clampedLeft;
      height = clampedBottom - clampedTop;
      mode = 'landscape';
    } else {
      // In portrait, frame the girl cleanly in the center and float title/lyrics + veil in the upper cobalt sky
      width = Math.max(260, vw - marginX * 2);
      height = clamp(vh * 0.28, 210, 276);
      left = (vw - width) * 0.5;
      top = clamp(vh * 0.06, 32, 74);
      mode = 'portrait';
    }

    stageRect = {left, top, width, height, mode};
    stageNorm = {
      left: left / Math.max(1, vw),
      top: top / Math.max(1, vh),
      width: width / Math.max(1, vw),
      height: height / Math.max(1, vh)
    };

    sceneStage.classList.toggle('is-portrait', mode === 'portrait');
    skyStage.classList.toggle('is-portrait', mode === 'portrait');
    skyStage.style.left = `${left.toFixed(1)}px`;
    skyStage.style.top = `${top.toFixed(1)}px`;
    skyStage.style.width = `${width.toFixed(1)}px`;
    skyStage.style.height = `${height.toFixed(1)}px`;

    stageScale = mode === 'portrait'
      ? clamp(width / 460, 0.78, 1.06)
      : clamp(Math.min(width / 730, height / 378), 0.72, 1.32);
    document.documentElement.style.setProperty('--stage-scale', stageScale.toFixed(4));
    resizeCanvas();
    media.fitSingleLine();
  }

  function resizeCanvas() {
    const shaderDprCap = Math.min(window.innerWidth || 0, window.innerHeight || 0) <= 820 ? 1.0 : 1.15;
    dpr = Math.min(window.devicePixelRatio || 1, MAX_DPR);
    if (skyShader) skyShader.resize(shaderDprCap);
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
    const pulse = 0.5 + 0.5 * Math.sin(t * 2.05);
    const accent = Math.pow(Math.max(0, Math.sin(t * 2.60)), 7) * 0.28;
    for (let i = 0; i < previewBands.length; i++) {
      const p = i / (previewBands.length - 1);
      // Natural musical spectral slope: warm full bass crown at p=0 cascading smoothly through mids and treble
      const bassCrown = Math.exp(-p * p * 18.0) * 0.42;
      const midBody = Math.pow(1 - p, 0.85) * (0.48 + 0.52 * Math.cos(p * Math.PI * 0.5));
      const wave1 = 0.54 + 0.46 * Math.sin(p * 6.8 - t * 1.9);
      const wave2 = 0.52 + 0.48 * Math.sin(p * 13.5 + t * 2.6);
      const shimmer = Math.pow(Math.max(0, Math.sin(p * 22.0 - t * 3.7)), 4) * 0.14;
      previewBands[i] = clamp(
        (bassCrown + (0.08 + 0.34 * wave1 * (0.68 + 0.32 * wave2) + shimmer) * midBody + accent * (1 - p * 0.65)) * (0.80 + 0.22 * pulse),
        0,
        0.58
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
      currentBeat = Math.pow(Math.max(0, Math.sin(timestamp * 2.60)), 8);
      currentOnset = Math.pow(Math.max(0, Math.sin(timestamp * 5.2 + 0.4)), 12) * 0.85;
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
    let maxHeight = 0;
    let maxInput = 0;
    let energySum = 0;
    for (let i = 0; i < SPEC_BINS; i++) {
      const rawEnergy = liveAudio ? sampleBandEnergy(i, SPEC_BINS, bands) : 0;
      const target = settings.showSpectrum ? rawEnergy : 0;
      energySum += rawEnergy;
      if (target > maxInput) maxInput = target;
      let nextVal = Math.max(target, heights[i] * decay);
      if (nextVal < 0.0012 && target === 0) nextVal = 0;
      heights[i] = nextVal;
      if (nextVal > maxHeight) maxHeight = nextVal;
    }

    const avgEnergy = clamp((energySum / SPEC_BINS) * 1.65, 0, 1);
    const energyRise = avgEnergy - prevAvgEnergy;
    prevAvgEnergy = avgEnergy;

    haloCooldown = Math.max(0, haloCooldown - dtSec);
    if (settings.showSpectrum && settings.solarHalo && liveAudio && avgEnergy > 0.14) {
      if (haloCooldown <= 0 && (currentBeat > 0.34 || currentOnset > 0.40 || energyRise > 0.07)) {
        haloCooldown = 0.58;
        if (halos.length >= MAX_HALOS) halos.shift();
        haloSeedCounter = (haloSeedCounter + 1) % 97;
        halos.push({
          age: 0,
          life: 1.45,
          strength: clamp(0.46 + currentBeat * 0.36 + avgEnergy * 0.28, 0.38, 0.96),
          seed: haloSeedCounter * 0.137
        });
        gustPhase = 0;
        gustStrength = clamp(0.55 + currentBeat * 0.45, 0.4, 1);
      }
    }
    for (let i = halos.length - 1; i >= 0; i--) {
      halos[i].age += dtSec;
      if (halos[i].age >= halos[i].life) halos.splice(i, 1);
    }
    if (gustStrength > 0.005) {
      gustPhase = Math.min(1.25, gustPhase + dtSec * 1.35);
      gustStrength *= Math.exp(-dtSec * 2.1);
      if (gustPhase >= 1.2) gustStrength = 0;
    }

    const hasEnergy = settings.showSpectrum && (maxInput > 0.004 || maxHeight > 0.004);
    media.setAudioActive(liveAudio && (maxInput > 0.004 || avgEnergy > 0.008));
    const mediaMoving = media.step(timestamp, dtSec, offline);
    const mediaState = media.getState();

    if (hasEnergy) {
      presence = Math.min(1, presence + dt / 260);
    } else {
      presence = Math.max(0, presence - dt / 680);
    }

    const raysOnly = !settings.showSpectrum || settings.spectrumStyle === 'sun-rays';
    const styleIdx = raysOnly ? 2 : settings.spectrumStyle === 'prism-caustics' ? 1 : 0;
    const colorModeIdx = settings.spectrumColorMode === 'cloud' ? 1 : settings.spectrumColorMode === 'custom' ? 2 : 0;
    const restingAlpha = !raysOnly && settings.showSpectrum && mediaState.clockOpacity > 0.01
      ? mediaState.clockOpacity * 0.42
      : 0;

    if (!warmup && skyShader) {
      skyShader.render({
        heights,
        time: timestamp,
        presence: raysOnly ? 0 : presence,
        resting: restingAlpha,
        energy: liveAudio ? avgEnergy : 0,
        beat: liveAudio ? currentBeat : 0,
        glow: settings.glowStrength,
        sunbeam: settings.showSunOptics ? settings.sunbeamStrength : 0,
        bokeh: settings.showSunOptics ? settings.bokehDensity : 0,
        styleIdx,
        colorModeIdx,
        mirror: settings.spectrumMirror,
        showHalo: settings.solarHalo,
        accentRgb: hexToRgb(settings.accentColor),
        stageNorm,
        halos,
        sunPos,
        gustPhase,
        gustStrength
      });
      framesDrawn++;
    }

    const opticsActive = settings.showSunOptics && (settings.sunbeamStrength > 0.01 || settings.bokehDensity > 0.01);
    const stillMoving = opticsActive || mediaMoving || syntheticActive || presence > 0.002 || maxHeight > 0.001 || halos.length > 0;
    if (!warmup && preview && stillMoving) {
      schedulePreview();
    }
  }

  function previewTick(now) {
    rafId = 0;
    if (document.hidden) return;
    const nowSec = now / 1000;
    const delta = previewLastTime === null ? 1 / 60 : Math.max(0, Math.min(0.2, nowSec - previewLastTime));
    previewLastTime = nowSec;
    step(nowSec, delta, 'realtime');
  }

  function receiveAudio(data) {
    if (streamId !== data.streamId) {
      streamId = data.streamId;
      heights.fill(0);
      halos.length = 0;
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
    window.museSummerSettings.merge(settings, values);
    if (prevMirror !== settings.spectrumMirror) {
      heights.fill(0);
    }
    if (prevStyle !== settings.spectrumStyle) {
      halos.length = 0;
    }
    const nextRaysOnly = !settings.showSpectrum || settings.spectrumStyle === 'sun-rays';
    const nextPrismCaustics = settings.showSpectrum && settings.spectrumStyle === 'prism-caustics';
    skyStage.classList.toggle('is-rays-only', nextRaysOnly);
    skyStage.classList.toggle('is-prism-caustics', nextPrismCaustics);

    const rootStyle = document.documentElement.style;
    document.documentElement.dataset.fontStyle = settings.fontStyle;
    rootStyle.setProperty('--video-brightness', String(settings.videoBrightness));
    rootStyle.setProperty('--vignette-alpha', String(settings.vignette));
    rootStyle.setProperty('--lyric-scale', String(settings.lyricScale));
    applyVideoState();
    media.setSettings(settings);
    if (preview) schedulePreview();
  }

  window.addEventListener('resize', () => {
    layoutStage();
  });
  document.addEventListener('visibilitychange', () => {
    applyVideoState();
    if (!document.hidden && preview) {
      previewLastTime = null;
      schedulePreview();
    }
  });
  window.addEventListener('pagehide', () => {
    disposeOfflineVideo();
  });

  window.museSummerDebug = Object.freeze({
    state() {
      const wcState = offlineVideo ? offlineVideo.getState() : null;
      return {
        video: inOfflineMode && wcState ? {
          readyState: wcState.ready && offlineFrameIndex >= 0 ? 4 : 0,
          width: wcState.width,
          height: wcState.height,
          duration: wcState.duration,
          currentTime: wcState.currentTime,
          playbackRate: clamp(settings.videoSpeed, 0.25, 2.5),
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
        media: media.getState(),
        shader: skyShader ? skyShader.state() : {webgl2: false},
        spectrum: {
          presence,
          framesDrawn,
          activeHalos: halos.length
        },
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
    updateSettings(window.museSummerSettings.fromQuery(location.search));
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
