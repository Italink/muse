(() => {
  const canvas = document.querySelector('#scene');
  const fallback = document.querySelector('#fallback');
  const bridge = window.muse ?? window.chrome?.webview;
  const query = new URLSearchParams(location.search);
  const preview = !bridge;
  const silent = query.get('silent') === '1';
  const empty = query.get('empty') === '1';

  const settingsLib = window.museObsidianSettings;
  const settings = {...settingsLib.defaults};
  const audioField = window.museObsidianAudio.createAudioField();
  const engraving = window.museObsidianEngraving.createEngravingSystem();
  const renderer = window.museObsidianRenderer.createRenderer(canvas, audioField, engraving);

  if (!renderer) {
    fallback.hidden = false;
    if (bridge) {
      bridge.postMessage({type: 'ready', version: 1, capabilities: {frameClock: true, parallelSlice: true}});
    }
    return;
  }

  let settingsSignature = '';
  let lastRealtimeFrame = -Infinity;
  let previewRaf = 0;
  let previewLastTime = null;
  let offlineQueue = Promise.resolve();
  let hostIdle = false;
  let forceRender = true;
  let renderCount = 0;

  window.museObsidianStats = {
    get frames() { return renderCount; },
    get settings() { return {...settings}; },
    get webgl2() { return renderer.gl instanceof WebGL2RenderingContext; }
  };

  function notifyHostActive() {
    if (!bridge || !hostIdle) return;
    hostIdle = false;
    bridge.postMessage({type: 'frameClock', version: 1, idle: false});
  }

  function resize() {
    const cssW = Math.max(1, canvas.clientWidth || window.innerWidth || 1280);
    const cssH = Math.max(1, canvas.clientHeight || window.innerHeight || 720);
    if (renderer.ensureSize(cssW, cssH, settings.renderScale)) {
      forceRender = true;
    }
  }

  function updateSettings(values) {
    const prevFont = settings.fontStyle;
    const prevNowPlaying = settings.showNowPlaying;
    const prevLyrics = settings.showLyrics;
    const prevScale = settings.renderScale;

    settingsLib.sanitize(values, settings);
    const nextSig = JSON.stringify(settings);
    if (nextSig === settingsSignature) return;
    settingsSignature = nextSig;

    if (prevFont !== settings.fontStyle || prevNowPlaying !== settings.showNowPlaying || prevLyrics !== settings.showLyrics) {
      engraving.refreshLayout(settings);
    }
    if (prevScale !== settings.renderScale) {
      resize();
    }
    forceRender = true;
    notifyHostActive();
  }

  function targetFpsInterval() {
    if (settings.frameRate === 'native') return 0;
    const fps = Number(settings.frameRate);
    if (!Number.isFinite(fps) || fps <= 0) return 0;
    return 1 / fps - (preview ? 0.0005 : 0.003);
  }

  function step(timestamp, delta, mode = 'realtime', warmup = false) {
    const offline = mode === 'offline';
    let elapsed = Math.max(0, Number(delta) || 0);

    if (!offline) {
      const interval = targetFpsInterval();
      const since = timestamp - lastRealtimeFrame;
      if (!forceRender && interval > 0 && lastRealtimeFrame !== -Infinity && since < interval) {
        return;
      }
      if (lastRealtimeFrame !== -Infinity) elapsed = Math.min(0.1, Math.max(0, since));
    }
    lastRealtimeFrame = timestamp;

    const audioState = audioField.step(timestamp, elapsed, settings, preview, silent, offline);
    const engraveState = engraving.step(timestamp, elapsed, settings, warmup);
    renderer.stepPhysics(timestamp, elapsed, settings);

    if (warmup) return;

    resize();
    const engraveDirty = engraving.consumeDirty();
    const swatchDirty = engraving.consumeSwatchDirty();
    renderer.render(timestamp, settings, audioState, {...engraveState, engraveDirty, swatchDirty});
    forceRender = false;
    renderCount++;
  }

  function commitOfflineFrame() {
    if (document.hidden) return Promise.resolve();
    return new Promise(resolve => requestAnimationFrame(resolve));
  }

  function previewTick(ms) {
    previewRaf = 0;
    const timestamp = ms / 1000;
    const delta = previewLastTime === null ? 0 : Math.min(0.1, Math.max(0, timestamp - previewLastTime));
    previewLastTime = timestamp;
    step(timestamp, delta, 'realtime', false);
    if (!document.hidden) {
      previewRaf = requestAnimationFrame(previewTick);
    }
  }

  function ensurePreviewLoop() {
    if (!preview || previewRaf || document.hidden) return;
    previewRaf = requestAnimationFrame(previewTick);
  }

  window.addEventListener('resize', () => {
    resize();
    notifyHostActive();
  });

  window.addEventListener('visibilitychange', () => {
    if (!document.hidden) {
      forceRender = true;
      notifyHostActive();
      ensurePreviewLoop();
    }
  });

  canvas.addEventListener('webglcontextlost', event => {
    event.preventDefault();
  });

  if (bridge) {
    bridge.addEventListener('message', ({data}) => {
      if (data?.version !== 1) return;
      if (data.type === 'settings' && data.values) {
        updateSettings(data.values);
      } else if (data.type === 'audio' && Array.isArray(data.bands)) {
        audioField.receiveAudio(data);
        notifyHostActive();
      } else if (data.type === 'media') {
        engraving.receiveMedia(data, settings);
        forceRender = true;
        notifyHostActive();
      } else if (data.type === 'mediaPosition') {
        engraving.receiveMediaPosition(data);
        notifyHostActive();
      } else if (data.type === 'frame' && Number.isFinite(data.timestamp) && Number.isFinite(data.delta)) {
        if (data.mode === 'offline') {
          const frameIndex = data.frameIndex;
          const ts = data.timestamp;
          const dt = data.delta;
          const warmup = Boolean(data.warmup);
          offlineQueue = offlineQueue.then(async () => {
            if (!warmup) await engraving.whenReady();
            step(ts, dt, 'offline', warmup);
            if (!warmup) await commitOfflineFrame();
            if (Number.isInteger(frameIndex)) {
              bridge.postMessage({type: 'frameDone', version: 1, frameIndex});
            }
          });
        } else if (!document.hidden) {
          step(data.timestamp, data.delta, 'realtime', false);
        }
      }
    });
    resize();
    updateSettings({});
    bridge.postMessage({type: 'ready', version: 1, capabilities: {frameClock: true, parallelSlice: true}});
  } else {
    resize();
    updateSettings(settingsLib.fromQuery(location.search));
    if (!empty) {
      engraving.injectPreviewMedia(settings);
    }
    const startSec = Number(query.get('t'));
    if (query.has('t') && Number.isFinite(startSec) && startSec >= 0) {
      engraving.whenReady().then(() => {
        const steps = Math.max(1, Math.min(180, Math.round(Math.max(0.5, startSec) * 30)));
        const dt = startSec > 0 ? startSec / steps : 1 / 60;
        for (let i = 1; i <= steps; i++) {
          step(i * dt, dt, 'offline', i < steps);
        }
      });
    } else {
      ensurePreviewLoop();
    }
  }
})();
