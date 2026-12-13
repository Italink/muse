(() => {
  'use strict';
  const video = document.createElement('video');
  video.muted = true;
  video.defaultMuted = true;
  video.loop = true;
  video.preload = 'auto';
  video.playsInline = true;
  const bridge = window.muse ?? window.chrome?.webview;
  const query = new URLSearchParams(location.search);
  const review = !bridge && query.get('h3Review') === '1';
  const source = window.rainH3Source;
  const {size: [W, H], rect: [X, Y, RW, RH], fps} = window.rainH3Layout;
  const plate = window.rainCityPhoto;
  let serial = 0;
  let uploads = 0;
  let baseUploads = 0;
  let attempting = false;
  let lastTry = -1e5;
  let failure = '';
  let pinned = null;
  let mediaTime = -1;
  let frameToken = 0;
  let flatFrame = null;
  let flatStamp = null;
  let offlineMode = false;
  let offlinePlayer = null;
  let offlineFrame = null;
  let offlineFrameIndex = -1;
  let offlineFrameTime = 0;

  const validPlate = () => plate.complete && plate.naturalWidth === W && plate.naturalHeight === H;
  const validPatch = () => video.readyState >= 2 && !video.seeking && video.videoWidth === RW && video.videoHeight === RH;
  const validOfflinePatch = () => offlineFrame !== null &&
    (offlineFrame.displayWidth || offlineFrame.codedWidth) === RW &&
    (offlineFrame.displayHeight || offlineFrame.codedHeight) === RH;

  const increment = (_now, meta) => {
    mediaTime = meta.mediaTime;
    frameToken++;
    video.requestVideoFrameCallback(increment);
  };

  function stamp() {
    const t = !video.paused && mediaTime >= 0 ? mediaTime : video.currentTime;
    return serial + ':' + frameToken + ':' + Math.floor(t * fps + 0.01);
  }

  if (video.requestVideoFrameCallback) video.requestVideoFrameCallback(increment);
  for (const evt of ['loadeddata', 'seeked']) video.addEventListener(evt, () => serial++);
  video.addEventListener('error', () => {
    if (offlineMode) return;
    failure = 'Media error ' + String(video.error?.code ?? 'unknown');
  });
  video.src = source;
  video.load();

  function stop() {
    if (!video.paused) video.pause();
  }

  function disposeOffline() {
    if (offlinePlayer) {
      offlinePlayer.close();
      offlinePlayer = null;
    }
    offlineFrame = null;
    offlineFrameIndex = -1;
    offlineFrameTime = 0;
  }

  window.addEventListener('pagehide', disposeOffline);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) stop();
  });

  const wrap = (t, d) => ((t % d) + d) % d;

  function clock(active, nowSec = 0, time = null) {
    if (offlineMode) {
      offlineMode = false;
      disposeOffline();
    }
    if (review || time !== null || !active || document.hidden) {
      stop();
      if (!review && time !== null && Number.isFinite(video.duration) && video.duration > 0) {
        const target = wrap(time, video.duration);
        if (pinned !== target) {
          pinned = target;
          video.currentTime = target;
        }
      }
      return;
    }
    pinned = null;
    if (video.paused && !attempting && !video.error && nowSec - lastTry > 0.9) {
      lastTry = nowSec;
      attempting = true;
      video.play()
        .then(() => {
          attempting = false;
          failure = '';
        })
        .catch(e => {
          attempting = false;
          failure = String(e?.message ?? e);
        });
    }
  }

  async function syncOffline(active, timestamp) {
    offlineMode = true;
    stop();
    try {
      if (!offlinePlayer) {
        offlinePlayer = window.museOfflineVideo.create(source);
      }
      const targetSec = active ? timestamp : 0;
      const sample = await offlinePlayer.getFrameAt(targetSec);
      if (!sample || !sample.frame) {
        offlineFrame = null;
        offlineFrameIndex = -1;
        return false;
      }
      offlineFrame = sample.frame;
      offlineFrameIndex = sample.index;
      offlineFrameTime = sample.timestampSec;
      failure = '';
      return validOfflinePatch();
    } catch (err) {
      failure = String(err?.message ?? err);
      offlineFrame = null;
      offlineFrameIndex = -1;
      return false;
    }
  }

  function attach(gl) {
    const tex = gl.createTexture();
    let filled = false;
    let last = null;
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, W, H);
    return {
      tex,
      refresh() {
        if (!validPlate()) return false;
        if (!filled) {
          gl.bindTexture(gl.TEXTURE_2D, tex);
          gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, gl.RGBA, gl.UNSIGNED_BYTE, plate);
          filled = true;
          baseUploads++;
        }
        if (offlineMode) {
          if (!validOfflinePatch()) return true;
          const frame = 'wc:' + offlineFrameIndex;
          if (frame !== last) {
            gl.bindTexture(gl.TEXTURE_2D, tex);
            gl.texSubImage2D(gl.TEXTURE_2D, 0, X, Y, gl.RGBA, gl.UNSIGNED_BYTE, offlineFrame);
            last = frame;
            uploads++;
          }
          return true;
        }
        if (!validPatch()) return true;
        const frame = stamp();
        if (frame !== last) {
          gl.bindTexture(gl.TEXTURE_2D, tex);
          gl.texSubImage2D(gl.TEXTURE_2D, 0, X, Y, gl.RGBA, gl.UNSIGNED_BYTE, video);
          last = frame;
          uploads++;
        }
        return true;
      }
    };
  }

  function flat(ctx, w, h, view) {
    if (!validPlate()) return false;
    if (!flatFrame) {
      flatFrame = document.createElement('canvas');
      flatFrame.width = W;
      flatFrame.height = H;
      flatFrame.getContext('2d').drawImage(plate, 0, 0);
    }
    if (offlineMode) {
      const frame = 'wc:' + offlineFrameIndex;
      if (validOfflinePatch() && frame !== flatStamp) {
        flatFrame.getContext('2d').drawImage(offlineFrame, X, Y);
        flatStamp = frame;
      }
    } else {
      const frame = stamp();
      if (validPatch() && frame !== flatStamp) {
        flatFrame.getContext('2d').drawImage(video, X, Y);
        flatStamp = frame;
      }
    }
    ctx.drawImage(flatFrame, view[0] * W, view[1] * H, view[2] * W, view[3] * H, 0, 0, w, h);
    return true;
  }

  async function reviewFrame(s) {
    if (!review) throw Error('Only available in isolated preview');
    if (video.readyState < 2 || !Number.isFinite(video.duration)) throw Error('Video not ready');
    stop();
    const t = Math.min(video.duration - 0.001, wrap(s, video.duration));
    if (!video.seeking && Math.abs(video.currentTime - t) < 0.00005) return;
    await new Promise((yes, no) => {
      const finish = () => {
        cleanup();
        yes();
      };
      const bad = () => {
        cleanup();
        no(Error('Seek/decode error'));
      };
      const timer = setTimeout(bad, 6000);
      function cleanup() {
        clearTimeout(timer);
        video.removeEventListener('seeked', finish);
        video.removeEventListener('error', bad);
      }
      video.addEventListener('seeked', finish);
      video.addEventListener('error', bad);
      video.currentTime = t;
    });
  }

  function state() {
    const wcState = offlinePlayer ? offlinePlayer.getState() : null;
    if (offlineMode) {
      return {
        ready: validPlate() && validOfflinePatch(),
        full: [W, H],
        rect: [X, Y, RW, RH],
        baseUploads,
        patchPixelsUploaded: uploads * RW * RH,
        width: wcState ? wcState.width : 0,
        height: wcState ? wcState.height : 0,
        duration: wcState ? wcState.duration : 0,
        time: offlineFrameTime,
        paused: true,
        uploads,
        error: failure || (wcState ? wcState.error : ''),
        offlineVideo: wcState
      };
    }
    return {
      ready: validPlate() && video.readyState >= 2,
      full: [W, H],
      rect: [X, Y, RW, RH],
      baseUploads,
      patchPixelsUploaded: uploads * RW * RH,
      width: video.videoWidth,
      height: video.videoHeight,
      duration: Number.isFinite(video.duration) ? video.duration : 0,
      time: video.currentTime,
      paused: video.paused,
      uploads,
      error: failure,
      offlineVideo: wcState
    };
  }

  window.rainH3Street = Object.freeze({attach, clock, syncOffline, flat, state, reviewFrame});
})();
