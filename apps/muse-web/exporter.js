(() => {
  'use strict';

  function effectiveOpacity(el, doc) {
    let op = 1;
    let node = el;
    while (node && node.nodeType === 1) {
      const style = doc.defaultView.getComputedStyle(node);
      if (style.display === 'none' || style.visibility === 'hidden') return 0;
      op *= parseFloat(style.opacity || '1');
      if (op <= 0.005) return 0;
      node = node.parentElement;
    }
    return op;
  }

  function drawCover(ctx, source, sw, sh, dx, dy, dw, dh) {
    if (!sw || !sh || !dw || !dh) return;
    const scale = Math.max(dw / sw, dh / sh);
    const cropW = dw / scale;
    const cropH = dh / scale;
    const sx = (sw - cropW) * 0.5;
    const sy = (sh - cropH) * 0.5;
    ctx.drawImage(source, sx, sy, cropW, cropH, dx, dy, dw, dh);
  }

  function compositeWidgetOverlay(iframe, ctx, dx, dy, dw, dh) {
    const win = iframe.contentWindow;
    const doc = iframe.contentDocument;
    if (!win || !doc || !doc.body) return;
    const vw = Math.max(1, win.innerWidth || dw);
    const vh = Math.max(1, win.innerHeight || dh);
    const sx = dw / vw;
    const sy = dh / vh;
    ctx.save();
    const canvases = doc.querySelectorAll('canvas');
    for (const c of canvases) {
      if (c.width <= 0 || c.height <= 0) continue;
      const op = effectiveOpacity(c, doc);
      if (op <= 0.005) continue;
      const rect = c.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) continue;
      ctx.globalAlpha = op;
      try {
        ctx.drawImage(c, dx + rect.left * sx, dy + rect.top * sy, rect.width * sx, rect.height * sy);
      } catch {}
    }
    ctx.restore();
  }

  function compositeIframe(iframe, ctx, width, height) {
    const win = iframe.contentWindow;
    const doc = iframe.contentDocument;
    if (!win || !doc || !doc.body) return;

    const vw = Math.max(1, win.innerWidth || width);
    const vh = Math.max(1, win.innerHeight || height);
    const sx = width / vw;
    const sy = height / vh;

    const bodyStyle = win.getComputedStyle(doc.body);
    ctx.save();
    ctx.globalAlpha = 1;
    ctx.fillStyle = bodyStyle.backgroundColor && bodyStyle.backgroundColor !== 'rgba(0, 0, 0, 0)'
      ? bodyStyle.backgroundColor
      : '#050b18';
    ctx.fillRect(0, 0, width, height);

    // 1. Draw base media layer (offline bg-canvas > playing bg-video > poster image)
    const bgCanvas = doc.querySelector('#bg-canvas');
    const bgVideo = doc.querySelector('#bg-video');
    const poster = doc.querySelector('#poster');
    let drewBase = false;

    if (bgCanvas && bgCanvas.width > 0 && bgCanvas.height > 0 && effectiveOpacity(bgCanvas, doc) > 0.01) {
      const rect = bgCanvas.getBoundingClientRect();
      ctx.globalAlpha = effectiveOpacity(bgCanvas, doc);
      ctx.drawImage(bgCanvas, rect.left * sx, rect.top * sy, rect.width * sx, rect.height * sy);
      drewBase = true;
    }
    if (!drewBase && bgVideo && bgVideo.readyState >= 2 && effectiveOpacity(bgVideo, doc) > 0.01) {
      const rect = bgVideo.getBoundingClientRect();
      ctx.globalAlpha = effectiveOpacity(bgVideo, doc);
      drawCover(ctx, bgVideo, bgVideo.videoWidth, bgVideo.videoHeight, rect.left * sx, rect.top * sy, rect.width * sx, rect.height * sy);
      drewBase = true;
    }
    if (!drewBase && poster && poster.complete && poster.naturalWidth > 0 && effectiveOpacity(poster, doc) > 0.01) {
      const rect = poster.getBoundingClientRect();
      ctx.globalAlpha = effectiveOpacity(poster, doc);
      drawCover(ctx, poster, poster.naturalWidth, poster.naturalHeight, rect.left * sx, rect.top * sy, rect.width * sx, rect.height * sy);
    }

    // 2. Draw all other visible canvases in DOM order (starfield, constellation, spectrum, lyric-fx, WebGL2 scenes)
    const canvases = doc.querySelectorAll('canvas');
    for (const c of canvases) {
      if (c === bgCanvas) continue;
      if (c.width <= 0 || c.height <= 0) continue;
      const op = effectiveOpacity(c, doc);
      if (op <= 0.005) continue;
      const rect = c.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) continue;
      ctx.globalAlpha = op;
      try {
        ctx.drawImage(c, rect.left * sx, rect.top * sy, rect.width * sx, rect.height * sy);
      } catch {
        // Ignore transient unready canvas frames
      }
    }

    // 3. Composite visible media overlay DOM (cover artwork, track title, artist, lyrics)
    const coverImgs = doc.querySelectorAll('img');
    for (const img of coverImgs) {
      if (img === poster || !img.complete || img.naturalWidth <= 0) continue;
      const op = effectiveOpacity(img, doc);
      if (op <= 0.01) continue;
      const rect = img.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) continue;
      ctx.save();
      ctx.globalAlpha = op;
      const radius = parseFloat(win.getComputedStyle(img).borderRadius || '0') * sx;
      if (radius > 0) {
        ctx.beginPath();
        ctx.roundRect(rect.left * sx, rect.top * sy, rect.width * sx, rect.height * sy, radius);
        ctx.clip();
      }
      drawCover(ctx, img, img.naturalWidth, img.naturalHeight, rect.left * sx, rect.top * sy, rect.width * sx, rect.height * sy);
      ctx.restore();
    }

    const textSelectors = '#track-title, #track-artist, #lyric-current, #lyric-prev, #lyric-next, [data-export-text], .track-title, .track-artist, .lyric-line';
    const textEls = doc.querySelectorAll(textSelectors);
    for (const el of textEls) {
      const text = (el.textContent || '').trim();
      if (!text) continue;
      const op = effectiveOpacity(el, doc);
      if (op <= 0.01) continue;
      const rect = el.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) continue;
      const st = win.getComputedStyle(el);
      const fontSize = parseFloat(st.fontSize || '16') * sy;
      ctx.save();
      ctx.globalAlpha = op;
      ctx.font = `${st.fontStyle || 'normal'} ${st.fontWeight || '400'} ${fontSize.toFixed(2)}px ${st.fontFamily || 'sans-serif'}`;
      ctx.fillStyle = st.color || '#ffffff';
      ctx.textBaseline = 'middle';
      const align = st.textAlign === 'left' || st.textAlign === 'start' ? 'left'
        : (st.textAlign === 'right' || st.textAlign === 'end' ? 'right' : 'center');
      ctx.textAlign = align;
      const tx = align === 'left' ? rect.left * sx
        : (align === 'right' ? rect.right * sx : (rect.left + rect.width * 0.5) * sx);
      const ty = (rect.top + rect.height * 0.5) * sy;
      ctx.shadowColor = 'rgba(4, 12, 28, 0.72)';
      ctx.shadowBlur = Math.max(4, fontSize * 0.32);
      ctx.fillText(text, tx, ty, rect.width * sx * 1.04);
      ctx.restore();
    }

    ctx.restore();
  }

  async function pickVideoEncoderConfig(width, height, fps) {
    if (typeof VideoEncoder === 'undefined' || typeof VideoFrame === 'undefined') return null;
    const bitrate = width >= 1920 ? (fps >= 50 ? 14_000_000 : 10_000_000) : (fps >= 50 ? 8_000_000 : 6_000_000);
    const codecs = ['avc1.640028', 'avc1.640032', 'avc1.4d002a', 'avc1.42e01f'];
    for (const codec of codecs) {
      const cfg = {
        codec,
        width,
        height,
        bitrate,
        framerate: fps,
        avc: {format: 'avc'}
      };
      try {
        const support = await VideoEncoder.isConfigSupported(cfg);
        if (support.supported) return support.config || cfg;
      } catch {
        // Try next codec profile
      }
    }
    return null;
  }

  async function pickAudioEncoderConfig(sampleRate, channels) {
    if (typeof AudioEncoder === 'undefined' || typeof AudioData === 'undefined') return null;
    const cfg = {
      codec: 'mp4a.40.2',
      sampleRate,
      numberOfChannels: channels,
      bitrate: 192_000
    };
    try {
      const support = await AudioEncoder.isConfigSupported(cfg);
      if (support.supported) return support.config || cfg;
    } catch {
      return null;
    }
    return null;
  }

  async function resampleAudioSlice(audioBuffer, startSec, endSec, targetRate = 48000) {
    const duration = Math.max(0.1, endSec - startSec);
    const frames = Math.max(1, Math.round(duration * targetRate));
    const offline = new OfflineAudioContext(2, frames, targetRate);
    const src = offline.createBufferSource();
    src.buffer = audioBuffer;
    src.connect(offline.destination);
    src.start(0, startSec, duration);
    return await offline.startRendering();
  }

  async function encodeAudioTrack(audioBuffer, startSec, endSec, audioEncoder, signal) {
    const rendered = await resampleAudioSlice(audioBuffer, startSec, endSec, 48000);
    const sr = rendered.sampleRate;
    const ch0 = rendered.getChannelData(0);
    const ch1 = rendered.numberOfChannels > 1 ? rendered.getChannelData(1) : ch0;
    const chunkSize = 1024;
    let offset = 0;
    while (offset < rendered.length) {
      if (signal?.aborted) throw new DOMException('Cancelled', 'AbortError');
      const count = Math.min(chunkSize, rendered.length - offset);
      const planar = new Float32Array(count * 2);
      planar.set(ch0.subarray(offset, offset + count), 0);
      planar.set(ch1.subarray(offset, offset + count), count);
      const data = new AudioData({
        format: 'f32-planar',
        sampleRate: sr,
        numberOfFrames: count,
        numberOfChannels: 2,
        timestamp: Math.round((offset / sr) * 1e6),
        data: planar
      });
      audioEncoder.encode(data);
      data.close();
      offset += count;
      if (audioEncoder.encodeQueueSize > 16) {
        await new Promise(r => setTimeout(r, 4));
      }
    }
    await audioEncoder.flush();
  }

  async function exportOfflineMp4(options) {
    const {
      mountExportIframe,
      mountExportWidget,
      exportWidgets = [],
      audioEngine,
      settings,
      mediaMeta,
      lyrics,
      startSec,
      endSec,
      width,
      height,
      fps,
      onProgress,
      signal
    } = options;

    const videoConfig = await pickVideoEncoderConfig(width, height, fps);
    const audioConfig = await pickAudioEncoderConfig(48000, 2);
    if (!videoConfig || !audioConfig) {
      return await exportRealtimeMediaRecorder(options);
    }

    onProgress?.({phase: 'decoding', percent: 3, detail: 'Decoding audio track...'});
    const audioBuffer = await audioEngine.decodeLoadedFile();
    const safeStart = Math.max(0, Math.min(audioBuffer.duration - 0.5, startSec));
    const safeEnd = Math.max(safeStart + 0.5, Math.min(audioBuffer.duration, endSec));

    if (signal?.aborted) throw new DOMException('Cancelled', 'AbortError');
    onProgress?.({phase: 'analyzing', percent: 8, detail: 'Analyzing spectrum and rhythm...'});
    const analyzed = await audioEngine.analyzeOffline(audioBuffer, safeStart, safeEnd, fps, settings);
    const totalFrames = analyzed.length;

    const muxer = new window.museMp4Muxer.Mp4Muxer({width, height, fps, sampleRate: 48000, channels: 2});
    let encoderError = null;
    const videoEncoder = new VideoEncoder({
      output: (chunk, meta) => muxer.addVideoChunk(chunk, meta),
      error: err => { encoderError = err; }
    });
    const audioEncoder = new AudioEncoder({
      output: (chunk, meta) => muxer.addAudioChunk(chunk, meta),
      error: err => { encoderError = err; }
    });
    videoEncoder.configure(videoConfig);
    audioEncoder.configure(audioConfig);

    onProgress?.({phase: 'audio', percent: 14, detail: 'Encoding AAC audio stream...'});
    await encodeAudioTrack(audioBuffer, safeStart, safeEnd, audioEncoder, signal);
    if (encoderError) throw encoderError;

    onProgress?.({phase: 'preparing', percent: 18, detail: 'Preparing offline wallpaper & widget surfaces...'});
    const session = await mountExportIframe(width, height);
    const widgetSessions = [];
    if (typeof mountExportWidget === 'function' && exportWidgets.length > 0) {
      for (const w of exportWidgets) {
        const wPx = Math.max(64, Math.round(w.relW * width));
        const hPx = Math.max(48, Math.round(w.relH * height));
        const ws = await mountExportWidget(w.slug, wPx, hPx);
        widgetSessions.push({
          ...ws,
          meta: w,
          dx: Math.round(w.relX * width),
          dy: Math.round(w.relY * height),
          dw: wPx,
          dh: hPx
        });
      }
    }
    const outCanvas = document.createElement('canvas');
    outCanvas.width = width;
    outCanvas.height = height;
    const outCtx = outCanvas.getContext('2d', {alpha: false});

    try {
      session.send({type: 'settings', version: 1, values: settings});
      const mediaMsg = {
        type: 'media',
        version: 1,
        title: mediaMeta.title || '',
        artist: mediaMeta.artist || '',
        album: mediaMeta.album || '',
        cover: mediaMeta.cover || '',
        lyrics: lyrics || ''
      };
      session.send(mediaMsg);
      for (const ws of widgetSessions) {
        ws.send({type: 'viewport', version: 1, renderPadding: 0});
        ws.send({type: 'settings', version: 1, values: ws.meta.settings});
        ws.send(mediaMsg);
      }

      const dt = 1 / fps;
      // Warmup 10 offline frames before recording so video decoder and lyric layout settle
      for (let w = 0; w < 10; w++) {
        if (signal?.aborted) throw new DOMException('Cancelled', 'AbortError');
        const ts = Math.max(0, safeStart - (10 - w) * dt);
        const posMsg = {
          type: 'mediaPosition',
          version: 1,
          position: safeStart,
          duration: audioBuffer.duration,
          playing: true,
          rate: 1
        };
        const audMsg = {
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: 'web-offline:1',
          timeSeconds: ts,
          bands: analyzed[0].bands,
          beatPulse: analyzed[0].beatPulse,
          onsetPulse: analyzed[0].onsetPulse
        };
        session.send(posMsg);
        session.send(audMsg);
        await session.stepOfflineFrame(-10 + w, ts, dt, true);
        for (const ws of widgetSessions) {
          ws.send(posMsg);
          ws.send(audMsg);
          await ws.stepOfflineFrame(-10 + w, ts, dt, true);
        }
      }

      for (let f = 0; f < totalFrames; f++) {
        if (signal?.aborted) throw new DOMException('Cancelled', 'AbortError');
        if (encoderError) throw encoderError;
        const sample = analyzed[f];
        const ts = safeStart + f * dt;
        const posMsg = {
          type: 'mediaPosition',
          version: 1,
          position: ts,
          duration: audioBuffer.duration,
          playing: true,
          rate: 1
        };
        const audMsg = {
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: 'web-offline:1',
          timeSeconds: ts,
          bands: sample.bands,
          beatPulse: sample.beatPulse,
          onsetPulse: sample.onsetPulse
        };
        session.send(posMsg);
        session.send(audMsg);

        await session.stepOfflineFrame(f, ts, dt, false);
        compositeIframe(session.iframe, outCtx, width, height);
        for (const ws of widgetSessions) {
          ws.send(posMsg);
          ws.send(audMsg);
          await ws.stepOfflineFrame(f, ts, dt, false);
          compositeWidgetOverlay(ws.iframe, outCtx, ws.dx, ws.dy, ws.dw, ws.dh);
        }

        const frame = new VideoFrame(outCanvas, {
          timestamp: Math.round((f / fps) * 1e6),
          duration: Math.round((1 / fps) * 1e6)
        });
        videoEncoder.encode(frame, {keyFrame: f % (fps * 2) === 0});
        frame.close();

        while (videoEncoder.encodeQueueSize > 8) {
          await new Promise(r => setTimeout(r, 8));
        }

        if (f % 3 === 0 || f === totalFrames - 1) {
          const pct = 20 + Math.round(((f + 1) / totalFrames) * 76);
          onProgress?.({
            phase: 'rendering',
            percent: pct,
            detail: `Rendering frame ${f + 1} / ${totalFrames} (${width}x${height} @ ${fps} fps)`
          });
        }
      }

      onProgress?.({phase: 'muxing', percent: 97, detail: 'Finalizing MP4 container...'});
      await videoEncoder.flush();
      if (encoderError) throw encoderError;
      videoEncoder.close();
      audioEncoder.close();

      const blob = muxer.finalize();
      onProgress?.({phase: 'done', percent: 100, detail: 'Export complete.'});
      return {blob, extension: 'mp4', engine: 'webcodecs'};
    } finally {
      session.dispose();
      for (const ws of widgetSessions) ws.dispose();
      try { if (videoEncoder.state !== 'closed') videoEncoder.close(); } catch {}
      try { if (audioEncoder.state !== 'closed') audioEncoder.close(); } catch {}
    }
  }

  async function exportRealtimeMediaRecorder(options) {
    const {
      mountExportIframe,
      mountExportWidget,
      exportWidgets = [],
      audioEngine,
      settings,
      mediaMeta,
      lyrics,
      startSec,
      endSec,
      width,
      height,
      fps,
      onProgress,
      signal
    } = options;

    if (typeof MediaRecorder === 'undefined') {
      throw new Error('This browser supports neither WebCodecs nor MediaRecorder video export.');
    }

    onProgress?.({phase: 'decoding', percent: 4, detail: 'Decoding audio for MediaRecorder fallback...'});
    const audioBuffer = await audioEngine.decodeLoadedFile();
    const safeStart = Math.max(0, Math.min(audioBuffer.duration - 0.5, startSec));
    const safeEnd = Math.max(safeStart + 0.5, Math.min(audioBuffer.duration, endSec));
    const duration = safeEnd - safeStart;
    const analyzed = await audioEngine.analyzeOffline(audioBuffer, safeStart, safeEnd, fps, settings);

    const session = await mountExportIframe(width, height);
    const outCanvas = document.createElement('canvas');
    outCanvas.width = width;
    outCanvas.height = height;
    const outCtx = outCanvas.getContext('2d', {alpha: false});

    const audioCtx = new (window.AudioContext || window.webkitAudioContext)();
    const dest = audioCtx.createMediaStreamDestination();
    const src = audioCtx.createBufferSource();
    src.buffer = audioBuffer;
    src.connect(dest);

    const canvasStream = outCanvas.captureStream(fps);
    const mixedStream = new MediaStream([...canvasStream.getVideoTracks(), ...dest.stream.getAudioTracks()]);
    const mimeCandidates = ['video/mp4;codecs=avc1,mp4a.40.2', 'video/webm;codecs=vp9,opus', 'video/webm;codecs=vp8,opus', 'video/webm'];
    const mimeType = mimeCandidates.find(m => MediaRecorder.isTypeSupported(m)) || '';
    const recorder = new MediaRecorder(mixedStream, mimeType ? {mimeType, videoBitsPerSecond: 10_000_000} : undefined);
    const chunks = [];
    recorder.ondataavailable = ev => { if (ev.data && ev.data.size > 0) chunks.push(ev.data); };

    try {
      session.send({type: 'settings', version: 1, values: settings});
      session.send({
        type: 'media',
        version: 1,
        title: mediaMeta.title || '',
        artist: mediaMeta.artist || '',
        album: mediaMeta.album || '',
        cover: mediaMeta.cover || '',
        lyrics: lyrics || ''
      });

      const stopped = new Promise(resolve => { recorder.onstop = resolve; });
      recorder.start(250);
      src.start(0, safeStart, duration);
      const wallStart = performance.now();
      let lastWall = wallStart;

      while (true) {
        if (signal?.aborted) {
          recorder.stop();
          throw new DOMException('Cancelled', 'AbortError');
        }
        const now = performance.now();
        const elapsed = (now - wallStart) / 1000;
        if (elapsed >= duration) break;
        const dt = Math.max(1 / 120, Math.min(0.1, (now - lastWall) / 1000));
        lastWall = now;
        const idx = Math.min(analyzed.length - 1, Math.floor(elapsed * fps));
        const ts = safeStart + elapsed;
        session.send({type: 'mediaPosition', version: 1, position: ts, duration: audioBuffer.duration, playing: true, rate: 1});
        session.send({
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: 'web-record:1',
          timeSeconds: ts,
          bands: analyzed[idx].bands,
          beatPulse: analyzed[idx].beatPulse,
          onsetPulse: analyzed[idx].onsetPulse
        });
        await session.stepOfflineFrame(idx, ts, dt, false);
        compositeIframe(session.iframe, outCtx, width, height);
        onProgress?.({
          phase: 'rendering',
          percent: Math.min(96, Math.round((elapsed / duration) * 95)),
          detail: `Recording ${elapsed.toFixed(1)}s / ${duration.toFixed(1)}s (MediaRecorder fallback)`
        });
        await new Promise(r => requestAnimationFrame(r));
      }

      recorder.stop();
      await stopped;
      const ext = mimeType.includes('mp4') ? 'mp4' : 'webm';
      const blob = new Blob(chunks, {type: mimeType || 'video/webm'});
      onProgress?.({phase: 'done', percent: 100, detail: 'Export complete.'});
      return {blob, extension: ext, engine: 'mediarecorder'};
    } finally {
      try { src.stop(); } catch {}
      try { await audioCtx.close(); } catch {}
      for (const t of canvasStream.getTracks()) t.stop();
      session.dispose();
    }
  }

  window.museWebExporter = Object.freeze({
    exportOfflineMp4,
    compositeIframe,
    supportsWebCodecs: () => typeof VideoEncoder !== 'undefined' && typeof AudioEncoder !== 'undefined' && typeof VideoFrame !== 'undefined'
  });
})();
