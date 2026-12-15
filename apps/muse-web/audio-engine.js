(() => {
  'use strict';

  const BAND_COUNT = 256;
  const HISTORY_SIZE = 8192;
  const FFT_SIZE = 2048;
  const HOP_SIZE = 256;
  const HOP_QUEUE_LIMIT = 36;

  const DEFAULT_ANALYSIS_CONFIG = Object.freeze({
    adapt: true,
    gainDb: 0,
    bandwidthOffset: 1,
    peakWidth: 1.5,
    contrast: 1.2,
    valleyFloor: 0.02,
    toneWeight: 0.85
  });

  function clamp(v, lo, hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }

  function unit(v) {
    return v < 0 ? 0 : (v > 1 ? 1 : v);
  }

  let sharedWasmPromise = null;
  function loadMainWasmModule() {
    if (!sharedWasmPromise) {
      if (typeof window.createMuseDspModule !== 'function') {
        return Promise.reject(new Error('muse C++ WASM module (wasm/muse-dsp.js) is not loaded.'));
      }
      sharedWasmPromise = window.createMuseDspModule({
        locateFile: path => `./wasm/${path}`
      });
    }
    return sharedWasmPromise;
  }

  function syntheticFrame(t) {
    const bands = new Array(BAND_COUNT);
    const beatCycle = (t * 1.85) % 1;
    const beatPulse = Math.exp(-beatCycle * 5.8);
    const onsetCycle = (t * 3.7) % 1;
    const onsetPulse = Math.exp(-onsetCycle * 7.5) * 0.7;
    for (let i = 0; i < BAND_COUNT; i++) {
      const u = i / (BAND_COUNT - 1);
      const bass = Math.exp(-Math.pow((u - 0.14) / 0.11, 2)) * (0.52 + 0.44 * beatPulse);
      const mid = Math.exp(-Math.pow((u - 0.42) / 0.17, 2)) * (0.38 + 0.32 * Math.sin(t * 2.1 + u * 8));
      const high = Math.exp(-Math.pow((u - 0.72) / 0.15, 2)) * (0.24 + 0.24 * Math.sin(t * 3.4 - u * 11));
      const shimmer = 0.06 + 0.07 * Math.sin(t * 4.8 + i * 0.21) * Math.cos(t * 1.9 - i * 0.09);
      bands[i] = unit((bass + mid + high + shimmer) * 0.76);
    }
    return {bands, beatPulse, onsetPulse};
  }

  function decodeId3Text(bytes, encoding) {
    try {
      if (encoding === 0) return new TextDecoder('iso-8859-1').decode(bytes).replace(/\0+$/, '').trim();
      if (encoding === 1) return new TextDecoder('utf-16').decode(bytes).replace(/\0+$/, '').trim();
      if (encoding === 2) return new TextDecoder('utf-16be').decode(bytes).replace(/\0+$/, '').trim();
      return new TextDecoder('utf-8').decode(bytes).replace(/\0+$/, '').trim();
    } catch {
      return '';
    }
  }

  function bytesToBase64(bytes) {
    let binary = '';
    const chunk = 0x8000;
    for (let i = 0; i < bytes.length; i += chunk) {
      binary += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
    }
    return btoa(binary);
  }

  function parseFilenameMeta(filename) {
    const stem = String(filename || '').replace(/\.[^.]+$/, '').trim();
    const dashIdx = stem.indexOf(' - ');
    if (dashIdx > 0 && dashIdx < stem.length - 3) {
      return {
        artist: stem.slice(0, dashIdx).trim(),
        title: stem.slice(dashIdx + 3).trim(),
        album: ''
      };
    }
    return {title: stem || 'Untitled Track', artist: '', album: ''};
  }

  function parseAudioTags(buffer, filename) {
    const fallback = parseFilenameMeta(filename);
    const meta = {title: fallback.title, artist: fallback.artist, album: '', cover: '', embeddedLyrics: ''};
    const bytes = new Uint8Array(buffer);
    if (bytes.length < 10) return meta;
    if (bytes[0] === 0x49 && bytes[1] === 0x44 && bytes[2] === 0x33) {
      const major = bytes[3];
      const tagSize = ((bytes[6] & 0x7f) << 21) | ((bytes[7] & 0x7f) << 14) | ((bytes[8] & 0x7f) << 7) | (bytes[9] & 0x7f);
      const end = Math.min(bytes.length, 10 + tagSize);
      let pos = 10;
      const flags = bytes[5];
      if ((flags & 0x40) && pos + 4 <= end) {
        const extSize = major >= 4
          ? (((bytes[pos] & 0x7f) << 21) | ((bytes[pos + 1] & 0x7f) << 14) | ((bytes[pos + 2] & 0x7f) << 7) | (bytes[pos + 3] & 0x7f))
          : ((bytes[pos] << 24) | (bytes[pos + 1] << 16) | (bytes[pos + 2] << 8) | (bytes[pos + 3]));
        pos += major >= 4 ? extSize : extSize + 4;
      }
      while (pos + 10 <= end && major >= 3) {
        const id = String.fromCharCode(bytes[pos], bytes[pos + 1], bytes[pos + 2], bytes[pos + 3]);
        if (id === '\0\0\0\0') break;
        const size = major >= 4
          ? (((bytes[pos + 4] & 0x7f) << 21) | ((bytes[pos + 5] & 0x7f) << 14) | ((bytes[pos + 6] & 0x7f) << 7) | (bytes[pos + 7] & 0x7f))
          : (((bytes[pos + 4] << 24) | (bytes[pos + 5] << 16) | (bytes[pos + 6] << 8) | bytes[pos + 7]) >>> 0);
        pos += 10;
        if (size <= 0 || pos + size > end) break;
        const payload = bytes.subarray(pos, pos + size);
        if (id === 'TIT2' && payload.length > 1) {
          const val = decodeId3Text(payload.subarray(1), payload[0]);
          if (val) meta.title = val;
        } else if (id === 'TPE1' && payload.length > 1) {
          const val = decodeId3Text(payload.subarray(1), payload[0]);
          if (val) meta.artist = val;
        } else if (id === 'TALB' && payload.length > 1) {
          const val = decodeId3Text(payload.subarray(1), payload[0]);
          if (val) meta.album = val;
        } else if (id === 'USLT' && !meta.embeddedLyrics && payload.length > 6) {
          const enc = payload[0];
          let cursor = 4;
          if (enc === 1 || enc === 2) {
            while (cursor + 1 < payload.length && !(payload[cursor] === 0 && payload[cursor + 1] === 0)) cursor += 2;
            cursor += 2;
          } else {
            while (cursor < payload.length && payload[cursor] !== 0) cursor++;
            cursor += 1;
          }
          if (cursor < payload.length) {
            const text = decodeId3Text(payload.subarray(cursor), enc);
            if (text && /\[\d{1,2}:\d{2}/.test(text)) meta.embeddedLyrics = text;
          }
        } else if (id === 'APIC' && !meta.cover && payload.length > 12) {
          const enc = payload[0];
          let cursor = 1;
          while (cursor < payload.length && payload[cursor] !== 0) cursor++;
          const mime = new TextDecoder('iso-8859-1').decode(payload.subarray(1, cursor)).toLowerCase();
          cursor += 2;
          if (enc === 1 || enc === 2) {
            while (cursor + 1 < payload.length && !(payload[cursor] === 0 && payload[cursor + 1] === 0)) cursor += 2;
            cursor += 2;
          } else {
            while (cursor < payload.length && payload[cursor] !== 0) cursor++;
            cursor += 1;
          }
          const imgBytes = payload.subarray(cursor);
          const safeMime = mime.includes('png') ? 'image/png' : (mime.includes('jpeg') || mime.includes('jpg') ? 'image/jpeg' : '');
          if (safeMime && imgBytes.length > 64 && imgBytes.length <= 900000) {
            meta.cover = `data:${safeMime};base64,${bytesToBase64(imgBytes)}`;
          }
        }
        pos += size;
      }
    }
    return meta;
  }

  function extractAnalysisPatch(wallpaperSettings) {
    if (!wallpaperSettings || typeof wallpaperSettings !== 'object') return {};
    const patch = {};
    if (typeof wallpaperSettings.analysisAdapt === 'boolean') patch.adapt = wallpaperSettings.analysisAdapt;
    if (Number.isFinite(Number(wallpaperSettings.analysisGainDb))) patch.gainDb = Number(wallpaperSettings.analysisGainDb);
    if (Number.isFinite(Number(wallpaperSettings.analysisResponse))) patch.bandwidthOffset = Number(wallpaperSettings.analysisResponse);
    if (Number.isFinite(Number(wallpaperSettings.analysisPeakWidth))) patch.peakWidth = Number(wallpaperSettings.analysisPeakWidth);
    if (Number.isFinite(Number(wallpaperSettings.analysisContrast))) patch.contrast = Number(wallpaperSettings.analysisContrast);
    if (Number.isFinite(Number(wallpaperSettings.analysisValleyFloor))) patch.valleyFloor = Number(wallpaperSettings.analysisValleyFloor);
    if (Number.isFinite(Number(wallpaperSettings.analysisToneWeight))) patch.toneWeight = Number(wallpaperSettings.analysisToneWeight);
    return patch;
  }

  class MuseWebAudioEngine {
    constructor() {
      this.mode = 'demo';
      this.analysisConfig = {...DEFAULT_ANALYSIS_CONFIG};
      const isTouchOrMobile = Boolean(
        (window.matchMedia && window.matchMedia('(pointer: coarse)').matches)
        || /Mobi|Android|iPhone|iPad|iPod|HarmonyOS|MicroMessenger|Quark|UCBrowser/i.test(navigator.userAgent || '')
      );
      const engineParam = new URLSearchParams(window.location.search).get('audioEngine');
      // Mobile browsers evict background <video> whenever an unmuted <audio> HTMLMediaElement starts.
      // Use Web Audio API AudioBufferSourceNode on mobile so zero <audio> element ever steals media focus.
      this.useBufferPlayback = engineParam === 'buffer'
        ? true
        : (engineParam === 'element' ? false : isTouchOrMobile);

      this.audioEl = document.createElement('audio');
      this.audioEl.crossOrigin = 'anonymous';
      this.audioEl.preload = 'auto';
      this.audioEl.loop = true;
      this.audioEl.volume = 1.0;
      this.outputVolume = 0.78;

      this.bufSource = null;
      this.bufPlaying = false;
      this.bufStartCtxTime = 0;
      this.bufOffsetSec = 0;
      this.bufDuration = 0;
      this.trackLoadToken = 0;
      this.preloadBufferPromise = null;
      this.decodedUrlCache = new Map();
      this.unlockInFlight = null;
      this.playbackListeners = new Set();

      this.audioEl.addEventListener('play', () => this.emitPlayback('play'));
      this.audioEl.addEventListener('pause', () => this.emitPlayback('pause'));
      this.audioEl.addEventListener('seeked', () => this.emitPlayback('seeked'));

      this.ctx = null;
      this.mediaNode = null;
      this.outputGain = null;
      this.mediaConnectedToBus = false;
      this.streamNode = null;
      this.liveGain = null;
      this.silentSink = null;
      this.stereoBus = null;
      this.zeroBands = new Array(BAND_COUNT).fill(0);

      // AudioWorklet -> DSP Worker (C++ WASM SIMD128) state
      this.workletNode = null;
      this.dspWorker = null;
      this.workletInitPromise = null;
      this.workletReady = false;
      this.dspBackend = 'initializing';
      this.workerSampleRate = 48000;
      this.hopQueue = [];
      this.clockOffsetSec = null;
      this.lastPlayheadAudioSec = -1;
      this.outBandsBuffers = [new Array(BAND_COUNT).fill(0), new Array(BAND_COUNT).fill(0)];
      this.outBufIdx = 0;
      this.workerBands = new Array(BAND_COUNT).fill(0);
      this.workerBeatPulse = 0;
      this.workerOnsetPulse = 0;
      this.workerSeq = 0;
      this.lastSentWorkerSeq = -1;
      this.lastWorkerSentAt = 0;
      this.lastWorkerMsgAt = 0;
      this.lastNonZeroWorkerAt = 0;
      this.lastCtxResumeAt = 0;
      this.workerFrameCount = 0;
      this.workerRmsDb = -120;
      this.workerAutoGainDb = 0;
      this.workerTempoBpm = 0;

      // Decoded-PCM C++ WASM fallback for mobile browsers that stall/zero MediaElementAudioSourceNode
      this.pcmSyncActive = false;
      this.pcmSyncLoading = false;
      this.pcmSyncFailed = false;
      this.pcmWasmMod = null;
      this.pcmWasmHandle = 0;
      this.pcmPtrL = 0;
      this.pcmPtrR = 0;
      this.pcmLastSamplePos = -1;
      this.pcmBands = new Array(BAND_COUNT).fill(0);
      this.pcmBeatPulse = 0;
      this.pcmOnsetPulse = 0;

      // Fallback AnalyserNode + main-thread C++ WASM handle if AudioWorklet is unavailable
      this.splitter = null;
      this.analyserL = null;
      this.analyserR = null;
      this.bufL = new Float32Array(HISTORY_SIZE);
      this.bufR = new Float32Array(HISTORY_SIZE);
      this.fallbackBands = new Array(BAND_COUNT).fill(0);
      this.fallbackWasmMod = null;
      this.fallbackWasmHandle = 0;
      this.fallbackPtrL = 0;
      this.fallbackPtrR = 0;
      this.lastSampleSig = '';
      this.cachedFallback = null;

      this.activeStream = null;
      this.objectUrl = null;
      this.fileUrl = null;
      this.fileBuffer = null;
      this.decodedBuffer = null;
      this.fileName = '';
      this.pendingDefaultTrack = false;
      this.userPaused = false;
      this.streamIdCounter = 1;
      this.currentStreamId = 'web-demo:1';
    }

    onPlaybackStateChange(fn) {
      if (typeof fn !== 'function') return () => {};
      this.playbackListeners.add(fn);
      return () => this.playbackListeners.delete(fn);
    }

    emitPlayback(eventName) {
      for (const fn of this.playbackListeners) {
        try { fn(eventName); } catch {}
      }
    }

    getDuration() {
      if (this.useBufferPlayback) {
        return this.decodedBuffer?.duration || this.bufDuration || 0;
      }
      return Number.isFinite(this.audioEl.duration) ? this.audioEl.duration : (this.decodedBuffer?.duration || 0);
    }

    getCurrentTime() {
      if (this.useBufferPlayback) {
        if (!this.bufPlaying || !this.ctx) return this.bufOffsetSec;
        const dur = this.getDuration();
        const elapsed = Math.max(0, this.ctx.currentTime - this.bufStartCtxTime);
        return dur > 0 ? ((this.bufOffsetSec + elapsed) % dur) : (this.bufOffsetSec + elapsed);
      }
      return this.audioEl.currentTime || 0;
    }

    getPlaybackRate() {
      if (this.useBufferPlayback) return 1;
      return this.audioEl.playbackRate || 1;
    }

    isPlaying() {
      if (this.mode !== 'file') return false;
      if (this.useBufferPlayback) return Boolean(this.bufPlaying);
      return !this.audioEl.paused;
    }

    playSilentUnlockTick() {
      if (!this.ctx) return;
      try {
        const silent = this.ctx.createBuffer(1, 1, 22050);
        const src = this.ctx.createBufferSource();
        src.buffer = silent;
        src.connect(this.ctx.destination);
        src.start(0);
      } catch {}
    }

    async decodeAudioBytes(arrayBuffer) {
      const copy = arrayBuffer.slice(0);
      if (this.ctx) {
        return await this.ctx.decodeAudioData(copy);
      }
      const OffCtx = window.OfflineAudioContext || window.webkitOfflineAudioContext;
      if (OffCtx) {
        const off = new OffCtx(2, 1, 48000);
        return await off.decodeAudioData(copy);
      }
      this.ensureContext();
      return await this.ctx.decodeAudioData(copy);
    }

    stopBufferSource(captureOffset = true) {
      if (captureOffset && this.bufPlaying) {
        this.bufOffsetSec = this.getCurrentTime();
      }
      if (this.bufSource) {
        try { this.bufSource.stop(); } catch {}
        try { this.bufSource.disconnect(); } catch {}
        this.bufSource = null;
      }
      this.bufPlaying = false;
    }

    startBufferSource(offsetSec = this.bufOffsetSec) {
      if (!this.ctx || !this.decodedBuffer) return false;
      this.stopBufferSource(false);
      const dur = this.decodedBuffer.duration || 0;
      const startAt = dur > 0 ? (((offsetSec % dur) + dur) % dur) : 0;
      const src = this.ctx.createBufferSource();
      src.buffer = this.decodedBuffer;
      src.loop = true;
      src.connect(this.outputGain);
      src.connect(this.stereoBus);
      src.start(0, startAt);
      this.bufSource = src;
      this.bufOffsetSec = startAt;
      this.bufStartCtxTime = this.ctx.currentTime;
      this.bufPlaying = true;
      this.emitPlayback('play');
      return true;
    }

    pausePlayback() {
      this.userPaused = true;
      if (this.useBufferPlayback) {
        const wasPlaying = this.bufPlaying;
        this.stopBufferSource(true);
        if (wasPlaying) this.emitPlayback('pause');
      } else {
        this.audioEl.pause();
      }
    }

    async prefetchAndDecodeUrl(url, token) {
      const cached = this.decodedUrlCache.get(url);
      if (cached) {
        if (token !== this.trackLoadToken) return null;
        this.fileBuffer = cached.fileBuffer;
        this.decodedBuffer = cached.decodedBuffer;
        this.bufDuration = cached.decodedBuffer.duration || 0;
        this.emitPlayback('duration');
        return cached.decodedBuffer;
      }
      const res = await fetch(url);
      if (!res.ok) throw new Error(`Failed to fetch audio track (${res.status}).`);
      const arr = await res.arrayBuffer();
      if (token !== this.trackLoadToken) return null;
      this.fileBuffer = arr;
      const buf = await this.decodeAudioBytes(arr);
      if (token !== this.trackLoadToken) return null;
      this.decodedUrlCache.set(url, {fileBuffer: arr, decodedBuffer: buf});
      this.decodedBuffer = buf;
      this.bufDuration = buf.duration || 0;
      this.emitPlayback('duration');
      return buf;
    }

    ensureContext() {
      if (!this.ctx) {
        const AudioCtx = window.AudioContext || window.webkitAudioContext;
        this.ctx = new AudioCtx();
        this.outputGain = this.ctx.createGain();
        this.outputGain.gain.value = this.outputVolume;
        this.outputGain.connect(this.ctx.destination);

        this.stereoBus = this.ctx.createGain();
        this.stereoBus.channelCount = 2;
        this.stereoBus.channelCountMode = 'explicit';
        this.stereoBus.channelInterpretation = 'speakers';

        this.silentSink = this.ctx.createGain();
        // Keep tiny sub-audible gain (-120 dB) so mobile Chromium/WebKit never culls AudioWorklet as dead silence
        this.silentSink.gain.value = 1e-6;
        this.silentSink.connect(this.ctx.destination);

        this.ctx.addEventListener('statechange', () => {
          if (this.ctx && this.ctx.state !== 'running' && this.mode === 'file' && !this.userPaused && !document.hidden) {
            this.ctx.resume().catch(() => {});
          }
        });

        this.initWorkletPipeline();
      }
      if (this.ctx.state !== 'running') {
        this.ctx.resume().catch(() => {});
      }
    }

    initWorkletPipeline() {
      if (this.workletInitPromise) return this.workletInitPromise;
      if (!this.ctx || !this.ctx.audioWorklet || typeof Worker === 'undefined') {
        this.workletInitPromise = this.initFallbackWasm().then(() => false);
        return this.workletInitPromise;
      }

      this.workletInitPromise = (async () => {
        try {
          await this.ctx.audioWorklet.addModule('./audio-worklet.js');
          const workletNode = new AudioWorkletNode(this.ctx, 'muse-pcm-tap', {
            numberOfInputs: 1,
            numberOfOutputs: 1,
            channelCount: 2,
            channelCountMode: 'explicit',
            channelInterpretation: 'speakers'
          });
          const worker = new Worker('./dsp-worker.js');
          const channel = new MessageChannel();

          const readyPromise = new Promise((resolve, reject) => {
            const timeout = setTimeout(() => reject(new Error('DSP worker WASM init timeout')), 10000);
            worker.onmessage = ev => {
              const msg = ev.data;
              if (!msg || typeof msg !== 'object') return;
              if (msg.type === 'ready') {
                clearTimeout(timeout);
                this.dspBackend = msg.backend || 'cpp-wasm';
                this.workerSampleRate = Number(msg.sampleRate) || this.ctx?.sampleRate || 48000;
                resolve(true);
                return;
              }
              if (msg.type === 'error') {
                clearTimeout(timeout);
                reject(new Error(msg.message || 'DSP worker init failed'));
                return;
              }
              if (msg.type === 'frame' && msg.bands) {
                const src = msg.bands;
                const dst = this.workerBands;
                if (dst.length !== src.length) dst.length = src.length;
                let maxBand = 0;
                for (let i = 0; i < src.length; i++) {
                  const v = src[i];
                  dst[i] = v;
                  if (v > maxBand) maxBand = v;
                }
                const nowSec = performance.now() / 1000;
                this.lastWorkerMsgAt = nowSec;
                if (maxBand > 0.003) {
                  this.lastNonZeroWorkerAt = nowSec;
                  if (this.pcmSyncActive) this.pcmSyncActive = false;
                }
                this.workerBeatPulse = msg.beatPulse || 0;
                this.workerOnsetPulse = msg.onsetPulse || 0;
                this.workerRmsDb = msg.rmsDb ?? -120;
                this.workerAutoGainDb = msg.autoGainDb ?? 0;
                this.workerTempoBpm = msg.tempoBpm ?? 0;
                this.workerSeq = msg.seq;
                this.workerFrameCount++;

                const sr = this.workerSampleRate || this.ctx?.sampleRate || 48000;
                const audioTimeSec = Number.isFinite(msg.samples) && msg.samples > 0
                  ? msg.samples / sr
                  : (this.hopQueue.length ? this.hopQueue[this.hopQueue.length - 1].audioTimeSec + HOP_SIZE / sr : 0);

                // Buffer slightly behind incoming WASAPI 10ms bursts and align with speaker outputLatency
                const outLat = Number(this.ctx?.outputLatency);
                const targetDelay = this.mode === 'file'
                  ? clamp(Number.isFinite(outLat) && outLat > 0 ? outLat : 0.028, 0.016, 0.052)
                  : 0.016;
                const desiredOffset = (audioTimeSec - targetDelay) - nowSec;
                if (this.clockOffsetSec === null || Math.abs(desiredOffset - this.clockOffsetSec) > 0.075) {
                  this.clockOffsetSec = desiredOffset;
                } else {
                  this.clockOffsetSec += (desiredOffset - this.clockOffsetSec) * 0.035;
                }

                if (this.hopQueue.length && audioTimeSec <= this.hopQueue[this.hopQueue.length - 1].audioTimeSec) {
                  this.hopQueue.length = 0;
                  this.lastPlayheadAudioSec = -1;
                }
                this.hopQueue.push({
                  audioTimeSec,
                  bands: src,
                  beatPulse: this.workerBeatPulse,
                  onsetPulse: this.workerOnsetPulse
                });
                if (this.hopQueue.length > HOP_QUEUE_LIMIT) {
                  this.hopQueue.splice(0, this.hopQueue.length - HOP_QUEUE_LIMIT);
                }
              }
            };
          });

          worker.onerror = err => {
            console.warn('[muse-web] DSP worker error:', err.message || err);
            this.workletReady = false;
          };

          worker.postMessage(
            {
              type: 'init',
              sampleRate: this.ctx.sampleRate,
              config: {...this.analysisConfig},
              audioPort: channel.port1
            },
            [channel.port1]
          );
          workletNode.port.postMessage(
            {type: 'attachWorkerPort', port: channel.port2},
            [channel.port2]
          );

          await readyPromise;

          this.stereoBus.connect(workletNode);
          workletNode.connect(this.silentSink);
          this.workletNode = workletNode;
          this.dspWorker = worker;
          this.workletReady = true;
          this.dspWorker.postMessage({type: 'active', value: this.mode !== 'demo'});
          return true;
        } catch (err) {
          console.warn('[muse-web] AudioWorklet/Worker unavailable, using main-thread WASM fallback:', err?.message || err);
          this.workletReady = false;
          await this.initFallbackWasm();
          return false;
        }
      })();
      return this.workletInitPromise;
    }

    async initFallbackWasm() {
      if (!this.ctx) return;
      if (!this.splitter) {
        this.splitter = this.ctx.createChannelSplitter(2);
        this.analyserL = this.ctx.createAnalyser();
        this.analyserR = this.ctx.createAnalyser();
        this.analyserL.fftSize = HISTORY_SIZE;
        this.analyserR.fftSize = HISTORY_SIZE;
        this.analyserL.smoothingTimeConstant = 0;
        this.analyserR.smoothingTimeConstant = 0;
        this.stereoBus.connect(this.splitter);
        this.splitter.connect(this.analyserL, 0);
        this.splitter.connect(this.analyserR, 1);
        this.analyserL.connect(this.silentSink);
        this.analyserR.connect(this.silentSink);
      }
      if (!this.fallbackWasmMod) {
        this.fallbackWasmMod = await loadMainWasmModule();
        this.fallbackPtrL = this.fallbackWasmMod._malloc(HISTORY_SIZE * 4);
        this.fallbackPtrR = this.fallbackWasmMod._malloc(HISTORY_SIZE * 4);
        this.fallbackWasmHandle = this.fallbackWasmMod._muse_wasm_create(this.ctx.sampleRate, 2, BAND_COUNT);
        this.applyFallbackWasmConfig();
        this.dspBackend = 'cpp-wasm-fallback';
      }
    }

    applyFallbackWasmConfig() {
      if (!this.fallbackWasmMod || !this.fallbackWasmHandle) return;
      const c = this.analysisConfig;
      this.fallbackWasmMod._muse_wasm_configure(
        this.fallbackWasmHandle,
        c.adapt ? 1 : 0,
        c.gainDb,
        c.bandwidthOffset,
        c.peakWidth,
        c.contrast,
        c.valleyFloor,
        c.toneWeight
      );
    }

    resetAnalyzers() {
      this.workerBands.fill(0);
      this.outBandsBuffers[0].fill(0);
      this.outBandsBuffers[1].fill(0);
      this.hopQueue.length = 0;
      this.clockOffsetSec = null;
      this.lastPlayheadAudioSec = -1;
      this.workerBeatPulse = 0;
      this.workerOnsetPulse = 0;
      this.lastSentWorkerSeq = -1;
      this.lastWorkerMsgAt = 0;
      this.lastNonZeroWorkerAt = 0;
      this.pcmLastSamplePos = -1;
      this.pcmBands.fill(0);
      this.pcmBeatPulse = 0;
      this.pcmOnsetPulse = 0;
      this.lastSampleSig = '';
      this.cachedFallback = null;
      if (this.pcmWasmMod && this.pcmWasmHandle) {
        this.pcmWasmMod._muse_wasm_reset(this.pcmWasmHandle);
      }
      if (this.workletNode) {
        try { this.workletNode.port.postMessage({type: 'reset'}); } catch {}
      }
      if (this.dspWorker) {
        this.dspWorker.postMessage({type: 'reset'});
      }
      if (this.fallbackWasmMod && this.fallbackWasmHandle) {
        this.fallbackWasmMod._muse_wasm_reset(this.fallbackWasmHandle);
      }
    }

    armContextFromGesture() {
      this.ensureContext();
      if (this.ctx && this.ctx.state !== 'running') {
        this.ctx.resume().catch(() => {});
      }
    }

    ensurePlayingIfExpected() {
      if (this.mode !== 'file' || this.userPaused || this.pendingDefaultTrack) return;
      this.ensureContext();
      if (this.ctx && this.ctx.state !== 'running') {
        this.ctx.resume().catch(() => {});
      }
      if (this.useBufferPlayback) {
        if (!this.bufPlaying && this.decodedBuffer) {
          this.startBufferSource(this.bufOffsetSec);
        }
        return;
      }
      if (this.audioEl && this.audioEl.paused && (this.fileUrl || this.objectUrl)) {
        this.audioEl.play().catch(() => {});
      }
    }

    setWorkerActive(isActive) {
      if (this.dspWorker) {
        this.dspWorker.postMessage({type: 'active', value: Boolean(isActive)});
      }
    }

    configureFromWallpaperSettings(wallpaperSettings) {
      const patch = extractAnalysisPatch(wallpaperSettings);
      this.analysisConfig = {...this.analysisConfig, ...patch};
      if (this.dspWorker) {
        this.dspWorker.postMessage({type: 'configure', patch});
      }
      this.applyFallbackWasmConfig();
      this.applyPcmWasmConfig();
    }

    applyPcmWasmConfig() {
      if (!this.pcmWasmMod || !this.pcmWasmHandle) return;
      const c = this.analysisConfig;
      this.pcmWasmMod._muse_wasm_configure(
        this.pcmWasmHandle,
        c.adapt ? 1 : 0,
        c.gainDb,
        c.bandwidthOffset,
        c.peakWidth,
        c.contrast,
        c.valleyFloor,
        c.toneWeight
      );
    }

    ensureDecodedPcmSync() {
      if (this.pcmSyncLoading || this.pcmSyncFailed) return;
      if (this.decodedBuffer && this.pcmWasmMod && this.pcmWasmHandle) {
        this.pcmSyncActive = true;
        return;
      }
      this.pcmSyncLoading = true;
      Promise.all([this.decodeLoadedFile(), loadMainWasmModule()])
        .then(([buf, mod]) => {
          this.pcmSyncLoading = false;
          if (!buf || !mod) return;
          if (this.pcmWasmHandle && this.pcmWasmMod) {
            this.pcmWasmMod._muse_wasm_destroy(this.pcmWasmHandle);
            this.pcmWasmHandle = 0;
          }
          this.pcmWasmMod = mod;
          if (!this.pcmPtrL) this.pcmPtrL = mod._malloc(HOP_SIZE * 4);
          if (!this.pcmPtrR) this.pcmPtrR = mod._malloc(HOP_SIZE * 4);
          this.pcmWasmHandle = mod._muse_wasm_create(buf.sampleRate, 2, BAND_COUNT);
          this.applyPcmWasmConfig();
          this.pcmLastSamplePos = -1;
          this.pcmSyncActive = true;
          this.dspBackend = 'cpp-wasm-pcm-sync';
        })
        .catch(() => {
          this.pcmSyncLoading = false;
          this.pcmSyncFailed = true;
        });
    }

    sampleDecodedPcmFrame(audioTimeSec) {
      const buf = this.decodedBuffer;
      const mod = this.pcmWasmMod;
      const h = this.pcmWasmHandle;
      if (!buf || !mod || !h) return null;
      const sr = buf.sampleRate;
      const total = buf.length;
      if (total < HOP_SIZE) return null;
      const chL = buf.getChannelData(0);
      const chR = buf.numberOfChannels > 1 ? buf.getChannelData(1) : chL;
      const targetPos = Math.floor(clamp(audioTimeSec, 0, buf.duration || (total / sr)) * sr);
      let cursor = this.pcmLastSamplePos;
      if (cursor < 0 || targetPos < cursor || (targetPos - cursor) > sr * 0.75) {
        mod._muse_wasm_reset(h);
        cursor = Math.max(0, targetPos - Math.min(total, Math.floor(sr * 0.6)));
      }
      let steps = 0;
      const maxSteps = 48;
      while (cursor + HOP_SIZE <= targetPos && steps < maxSteps) {
        mod.HEAPF32.set(chL.subarray(cursor, cursor + HOP_SIZE), this.pcmPtrL >> 2);
        mod.HEAPF32.set(chR.subarray(cursor, cursor + HOP_SIZE), this.pcmPtrR >> 2);
        mod._muse_wasm_push_planar(h, this.pcmPtrL, this.pcmPtrR, HOP_SIZE);
        cursor += HOP_SIZE;
        steps++;
      }
      if (steps > 0) {
        this.pcmLastSamplePos = cursor;
        const ptr = mod._muse_wasm_bands_f32(h) >> 2;
        for (let i = 0; i < BAND_COUNT; i++) this.pcmBands[i] = mod.HEAPF32[ptr + i];
        this.pcmBeatPulse = mod._muse_wasm_beat_pulse(h);
        this.pcmOnsetPulse = mod._muse_wasm_onset_pulse(h);
      }
      const outBuf = this.outBandsBuffers[this.outBufIdx ^= 1];
      if (outBuf.length !== BAND_COUNT) outBuf.length = BAND_COUNT;
      for (let i = 0; i < BAND_COUNT; i++) outBuf[i] = this.pcmBands[i];
      return {
        type: 'audio',
        version: 1,
        source: 'mix',
        streamId: this.currentStreamId,
        timeSeconds: audioTimeSec,
        bands: outBuf,
        beatPulse: this.pcmBeatPulse,
        onsetPulse: this.pcmOnsetPulse,
        fresh: true
      };
    }

    stopLiveStream() {
      if (this.liveGain) {
        try { this.liveGain.disconnect(); } catch {}
        this.liveGain = null;
      }
      if (this.streamNode) {
        try { this.streamNode.disconnect(); } catch {}
        this.streamNode = null;
      }
      if (this.activeStream) {
        for (const track of this.activeStream.getTracks()) track.stop();
        this.activeStream = null;
      }
    }

    setMediaBusConnected(connected) {
      if (!this.mediaNode || !this.stereoBus) return;
      if (connected && !this.mediaConnectedToBus) {
        this.mediaNode.connect(this.stereoBus);
        this.mediaConnectedToBus = true;
      } else if (!connected && this.mediaConnectedToBus) {
        try { this.mediaNode.disconnect(this.stereoBus); } catch {}
        this.mediaConnectedToBus = false;
      }
    }

    setModeDemo() {
      this.stopLiveStream();
      this.userPaused = true;
      this.stopBufferSource(true);
      this.audioEl.pause();
      this.setMediaBusConnected(false);
      this.mode = 'demo';
      this.currentStreamId = `web-demo:${++this.streamIdCounter}`;
      this.setWorkerActive(false);
      this.resetAnalyzers();
      this.emitPlayback('pause');
    }

    async loadLocalFile(file) {
      const token = ++this.trackLoadToken;
      this.stopLiveStream();
      this.stopBufferSource(false);
      this.ensureContext();
      if (this.useBufferPlayback) this.playSilentUnlockTick();
      await this.initWorkletPipeline();
      if (this.ctx.state !== 'running') {
        await this.ctx.resume().catch(() => {});
      }
      if (this.objectUrl) {
        URL.revokeObjectURL(this.objectUrl);
        this.objectUrl = null;
      }
      this.fileUrl = null;
      this.pendingDefaultTrack = false;
      this.fileName = file.name;
      this.fileBuffer = await file.arrayBuffer();
      this.decodedBuffer = null;
      this.bufOffsetSec = 0;
      this.bufDuration = 0;
      this.pcmSyncActive = false;
      this.pcmSyncFailed = false;
      this.pcmLastSamplePos = -1;
      const meta = parseAudioTags(this.fileBuffer, file.name);

      if (this.useBufferPlayback) {
        const buf = await this.decodeAudioBytes(this.fileBuffer);
        if (token !== this.trackLoadToken) {
          return {meta, duration: buf?.duration || 0};
        }
        this.decodedBuffer = buf;
        this.bufDuration = buf.duration || 0;
        this.mode = 'file';
        this.userPaused = false;
        this.currentStreamId = `web-file:${++this.streamIdCounter}`;
        this.setWorkerActive(true);
        this.resetAnalyzers();
        this.startBufferSource(0);
        return {meta, duration: this.bufDuration};
      }

      if (!this.mediaNode) {
        this.audioEl.volume = 1.0;
        this.mediaNode = this.ctx.createMediaElementSource(this.audioEl);
        // Pre-fader split: outputGain controls speaker loudness while stereoBus receives full-scale PCM
        this.mediaNode.connect(this.outputGain);
      }
      this.setMediaBusConnected(true);
      this.objectUrl = URL.createObjectURL(file);

      await new Promise((resolve, reject) => {
        const onLoaded = () => { cleanup(); resolve(); };
        const onErr = () => { cleanup(); reject(new Error('Unsupported or unreadable audio file.')); };
        const cleanup = () => {
          this.audioEl.removeEventListener('loadedmetadata', onLoaded);
          this.audioEl.removeEventListener('error', onErr);
        };
        this.audioEl.addEventListener('loadedmetadata', onLoaded, {once: true});
        this.audioEl.addEventListener('error', onErr, {once: true});
        this.audioEl.src = this.objectUrl;
        this.audioEl.load();
      });

      this.mode = 'file';
      this.userPaused = false;
      this.currentStreamId = `web-file:${++this.streamIdCounter}`;
      this.setWorkerActive(true);
      this.resetAnalyzers();
      await this.audioEl.play().catch(() => {});
      return {
        meta,
        duration: Number.isFinite(this.audioEl.duration) ? this.audioEl.duration : 0
      };
    }

    async loadUrlTrack(url, trackMeta = {}, options = {}) {
      const {autoPlay = false, stayPaused = false} = options;
      const token = ++this.trackLoadToken;
      this.stopLiveStream();
      this.stopBufferSource(false);
      if (this.objectUrl) {
        URL.revokeObjectURL(this.objectUrl);
        this.objectUrl = null;
      }
      this.fileUrl = url;
      this.fileBuffer = null;
      this.decodedBuffer = null;
      this.bufOffsetSec = 0;
      this.bufDuration = 0;
      this.pcmSyncActive = false;
      this.pcmSyncFailed = false;
      this.pcmLastSamplePos = -1;
      this.fileName = trackMeta.title ? `${trackMeta.title}.mp3` : 'default-track.mp3';

      const meta = {
        title: trackMeta.title || 'The Ocean',
        artist: trackMeta.artist || 'LiQWYD',
        album: trackMeta.album || '',
        cover: trackMeta.cover || '',
        embeddedLyrics: ''
      };

      if (this.useBufferPlayback) {
        // Never touch <audio> on mobile: fetch and decode straight to Web Audio buffer
        if (autoPlay) {
          this.ensureContext();
          if (this.ctx.state !== 'running') {
            this.ctx.resume().catch(() => {});
          }
          this.playSilentUnlockTick();
          this.pendingDefaultTrack = false;
          this.userPaused = false;
          this.mode = 'file';
          this.currentStreamId = `web-file:${++this.streamIdCounter}`;
          this.setWorkerActive(true);
          this.resetAnalyzers();
          const loadP = this.prefetchAndDecodeUrl(url, token);
          this.preloadBufferPromise = loadP.catch(() => null);
          const buf = await loadP;
          if (!buf || token !== this.trackLoadToken) {
            return {meta, duration: this.bufDuration, autoplayBlocked: false};
          }
          await this.initWorkletPipeline();
          if (this.ctx.state !== 'running') {
            await this.ctx.resume().catch(() => {});
          }
          if (token === this.trackLoadToken && !this.userPaused && this.mode === 'file') {
            this.startBufferSource(0);
          }
          return {meta, duration: buf.duration || 0, autoplayBlocked: false};
        }
        if (stayPaused) {
          this.pendingDefaultTrack = false;
          this.userPaused = true;
          this.mode = 'file';
          this.currentStreamId = `web-file:${++this.streamIdCounter}`;
          this.setWorkerActive(false);
          this.resetAnalyzers();
          this.preloadBufferPromise = this.prefetchAndDecodeUrl(url, token).catch(() => null);
          const cached = this.decodedUrlCache.get(url);
          return {meta, duration: cached?.decodedBuffer?.duration || 0, autoplayBlocked: false};
        }
        this.pendingDefaultTrack = true;
        this.mode = 'demo';
        this.setWorkerActive(false);
        this.preloadBufferPromise = this.prefetchAndDecodeUrl(url, token).catch(() => null);
        return {meta, duration: 0, autoplayBlocked: true};
      }

      this.audioEl.pause();
      await new Promise((resolve, reject) => {
        const onLoaded = () => { cleanup(); resolve(); };
        const onErr = () => { cleanup(); reject(new Error(`Unable to load track: ${url}`)); };
        const cleanup = () => {
          this.audioEl.removeEventListener('loadedmetadata', onLoaded);
          this.audioEl.removeEventListener('error', onErr);
        };
        this.audioEl.addEventListener('loadedmetadata', onLoaded, {once: true});
        this.audioEl.addEventListener('error', onErr, {once: true});
        this.audioEl.src = url;
        this.audioEl.load();
      });
      if (token !== this.trackLoadToken) {
        return {meta, duration: 0, autoplayBlocked: false};
      }

      const duration = Number.isFinite(this.audioEl.duration) ? this.audioEl.duration : 0;

      if (stayPaused) {
        this.pendingDefaultTrack = false;
        this.userPaused = true;
        this.mode = 'file';
        this.currentStreamId = `web-file:${++this.streamIdCounter}`;
        this.setWorkerActive(false);
        this.resetAnalyzers();
        this.audioEl.pause();
        return {meta, duration, autoplayBlocked: false};
      }

      // Try starting AudioContext + playback immediately; if browser blocks autoplay, wait for first gesture
      this.ensureContext();
      if (this.ctx.state !== 'running') {
        await Promise.race([
          this.ctx.resume().catch(() => {}),
          new Promise(r => setTimeout(r, 150))
        ]);
      }
      if (token !== this.trackLoadToken) {
        return {meta, duration, autoplayBlocked: false};
      }
      if (this.ctx.state !== 'running') {
        this.pendingDefaultTrack = true;
        this.mode = 'demo';
        this.setWorkerActive(false);
        return {meta, duration, autoplayBlocked: true};
      }

      await this.initWorkletPipeline();
      if (token !== this.trackLoadToken) {
        return {meta, duration, autoplayBlocked: false};
      }
      if (!this.mediaNode) {
        this.audioEl.volume = 1.0;
        this.mediaNode = this.ctx.createMediaElementSource(this.audioEl);
        this.mediaNode.connect(this.outputGain);
      }
      this.setMediaBusConnected(true);

      let autoplayBlocked = false;
      try {
        await this.audioEl.play();
      } catch {
        autoplayBlocked = true;
      }

      if (token !== this.trackLoadToken) {
        return {meta, duration, autoplayBlocked: false};
      }

      if (autoplayBlocked || this.audioEl.paused) {
        this.audioEl.pause();
        this.pendingDefaultTrack = true;
        this.mode = 'demo';
        this.setWorkerActive(false);
        return {meta, duration, autoplayBlocked: true};
      }

      this.pendingDefaultTrack = false;
      this.userPaused = false;
      this.mode = 'file';
      this.currentStreamId = `web-file:${++this.streamIdCounter}`;
      this.setWorkerActive(true);
      this.resetAnalyzers();
      return {meta, duration, autoplayBlocked: false};
    }

    async unlockDefaultTrack() {
      if (this.unlockInFlight) return await this.unlockInFlight;
      if (!this.pendingDefaultTrack || !this.fileUrl) return false;

      if (this.useBufferPlayback) {
        // Synchronously create/resume AudioContext and tick 1 silent sample inside the user gesture
        this.ensureContext();
        const resumePromise = this.ctx.state !== 'running' ? this.ctx.resume().catch(() => {}) : Promise.resolve();
        this.playSilentUnlockTick();
        const token = this.trackLoadToken;

        this.unlockInFlight = (async () => {
          try {
            await resumePromise;
            await this.initWorkletPipeline();
            let buf = this.decodedBuffer;
            if (!buf) {
              buf = await (this.preloadBufferPromise || this.prefetchAndDecodeUrl(this.fileUrl, token));
            }
            if (!buf || token !== this.trackLoadToken) {
              this.pendingDefaultTrack = true;
              return false;
            }
            if (this.ctx.state !== 'running') {
              await this.ctx.resume().catch(() => {});
            }
            this.pendingDefaultTrack = false;
            this.userPaused = false;
            this.mode = 'file';
            this.currentStreamId = `web-file:${++this.streamIdCounter}`;
            this.setWorkerActive(true);
            this.resetAnalyzers();
            this.startBufferSource(this.bufOffsetSec);
            return true;
          } catch {
            this.pendingDefaultTrack = true;
            this.mode = 'demo';
            this.setWorkerActive(false);
            return false;
          } finally {
            this.unlockInFlight = null;
          }
        })();
        return await this.unlockInFlight;
      }

      this.pendingDefaultTrack = false;
      this.userPaused = false;
      this.ensureContext();
      // Resume AudioContext and start playback synchronously inside the user gesture turn
      const resumePromise = this.ctx.state !== 'running' ? this.ctx.resume().catch(() => {}) : Promise.resolve();
      if (!this.mediaNode) {
        this.audioEl.volume = 1.0;
        this.mediaNode = this.ctx.createMediaElementSource(this.audioEl);
        this.mediaNode.connect(this.outputGain);
      }
      this.setMediaBusConnected(true);
      const playPromise = this.audioEl.play();
      try {
        await resumePromise;
        await playPromise;
        await this.initWorkletPipeline();
        this.mode = 'file';
        this.currentStreamId = `web-file:${++this.streamIdCounter}`;
        this.setWorkerActive(true);
        this.resetAnalyzers();
        return true;
      } catch {
        this.pendingDefaultTrack = true;
        this.mode = 'demo';
        this.setWorkerActive(false);
        return false;
      }
    }

    async decodeLoadedFile() {
      if (this.decodedBuffer) return this.decodedBuffer;
      if (this.preloadBufferPromise) {
        const pre = await this.preloadBufferPromise;
        if (pre) return pre;
      }
      if (!this.fileBuffer && this.fileUrl) {
        const res = await fetch(this.fileUrl);
        if (!res.ok) throw new Error(`Failed to fetch audio track (${res.status}).`);
        this.fileBuffer = await res.arrayBuffer();
      }
      if (!this.fileBuffer) throw new Error('Load a local audio file first.');
      this.decodedBuffer = await this.decodeAudioBytes(this.fileBuffer);
      this.bufDuration = this.decodedBuffer.duration || 0;
      return this.decodedBuffer;
    }

    async startSystemCapture() {
      if (!navigator.mediaDevices?.getDisplayMedia) {
        throw new Error('This browser does not support tab/system audio capture.');
      }
      this.stopLiveStream();
      this.stopBufferSource(true);
      this.audioEl.pause();
      let stream;
      try {
        stream = await navigator.mediaDevices.getDisplayMedia({
          video: true,
          audio: {
            echoCancellation: false,
            noiseSuppression: false,
            autoGainControl: false,
            channelCount: 2
          }
        });
      } catch {
        stream = await navigator.mediaDevices.getDisplayMedia({video: true, audio: true});
      }
      const audioTracks = stream.getAudioTracks();
      if (!audioTracks.length) {
        for (const t of stream.getTracks()) t.stop();
        throw new Error('No audio track was shared. Check "Share audio" in the browser picker.');
      }
      for (const v of stream.getVideoTracks()) v.stop();
      await this.attachLiveStream(stream, 'capture', 1.0);
      audioTracks[0].addEventListener('ended', () => {
        if (this.mode === 'capture') this.setModeDemo();
      });
    }

    async startMicrophone() {
      if (!navigator.mediaDevices?.getUserMedia) {
        throw new Error('This browser does not support microphone capture.');
      }
      this.stopLiveStream();
      this.stopBufferSource(true);
      this.audioEl.pause();
      let stream;
      try {
        stream = await navigator.mediaDevices.getUserMedia({
          audio: {echoCancellation: false, noiseSuppression: false, autoGainControl: false}
        });
      } catch {
        stream = await navigator.mediaDevices.getUserMedia({audio: true});
      }
      await this.attachLiveStream(stream, 'mic', 2.4);
    }

    async attachLiveStream(stream, mode, preampGain = 1.0) {
      this.ensureContext();
      await this.initWorkletPipeline();
      if (this.ctx.state === 'suspended') {
        await this.ctx.resume().catch(() => {});
      }
      this.setMediaBusConnected(false);
      this.activeStream = stream;
      this.streamNode = this.ctx.createMediaStreamSource(stream);
      this.liveGain = this.ctx.createGain();
      this.liveGain.gain.value = preampGain;
      this.streamNode.connect(this.liveGain);
      this.liveGain.connect(this.stereoBus);
      this.mode = mode;
      this.currentStreamId = `web-${mode}:${++this.streamIdCounter}`;
      this.setWorkerActive(true);
      this.resetAnalyzers();
    }

    resumeLocalFile() {
      if (!this.fileBuffer && !this.fileUrl && !this.decodedBuffer) return false;
      this.stopLiveStream();
      this.ensureContext();
      this.pendingDefaultTrack = false;
      this.userPaused = false;
      this.mode = 'file';
      this.currentStreamId = `web-file:${++this.streamIdCounter}`;
      this.setWorkerActive(true);
      this.resetAnalyzers();
      if (this.useBufferPlayback) {
        if (this.decodedBuffer) {
          this.startBufferSource(this.bufOffsetSec);
        } else if (this.preloadBufferPromise) {
          this.preloadBufferPromise.then(buf => {
            if (buf && this.mode === 'file' && !this.userPaused && !this.bufPlaying) {
              this.startBufferSource(this.bufOffsetSec);
            }
          });
        }
        return true;
      }
      this.setMediaBusConnected(true);
      this.audioEl.play().catch(() => {});
      return true;
    }

    setVolume(v) {
      this.outputVolume = clamp(v, 0, 1);
      if (this.outputGain) {
        this.outputGain.gain.value = this.outputVolume;
      } else {
        this.audioEl.volume = 1.0;
      }
    }

    togglePlay() {
      if (this.mode !== 'file') return false;
      this.ensureContext();
      if (this.ctx && this.ctx.state !== 'running') {
        this.ctx.resume().catch(() => {});
      }
      if (this.useBufferPlayback) {
        if (this.bufPlaying) {
          this.userPaused = true;
          this.stopBufferSource(true);
          this.emitPlayback('pause');
          return false;
        }
        this.userPaused = false;
        if (this.decodedBuffer) {
          this.startBufferSource(this.bufOffsetSec);
          return true;
        }
        return false;
      }
      if (this.audioEl.paused) {
        this.userPaused = false;
        this.audioEl.play().catch(() => {});
        return true;
      }
      this.userPaused = true;
      this.audioEl.pause();
      return false;
    }

    seek(seconds) {
      const dur = this.getDuration();
      if (this.mode !== 'file' || !(dur > 0)) return;
      const target = clamp(seconds, 0, Math.max(0, dur - 0.05));
      if (this.useBufferPlayback) {
        const wasPlaying = this.bufPlaying;
        this.bufOffsetSec = target;
        if (wasPlaying && this.decodedBuffer) {
          this.startBufferSource(target);
        } else {
          this.emitPlayback('seeked');
        }
      } else {
        this.audioEl.currentTime = target;
      }
      this.resetAnalyzers();
    }

    sampleFrame(timestampSeconds) {
      if (this.mode === 'demo') {
        const syn = syntheticFrame(timestampSeconds);
        return {
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: this.currentStreamId,
          timeSeconds: timestampSeconds,
          bands: syn.bands,
          beatPulse: syn.beatPulse,
          onsetPulse: syn.onsetPulse,
          fresh: true
        };
      }

      const t = this.mode === 'file' ? this.getCurrentTime() : timestampSeconds;

      // Mobile / WebView watchdog: resume suspended AudioContext and fall back to decoded-PCM C++ WASM
      // if MediaElementAudioSourceNode or AudioWorklet stalls or outputs zeros while audio is playing.
      if (this.mode === 'file' && this.isPlaying()) {
        if (this.ctx && this.ctx.state !== 'running' && (timestampSeconds - this.lastCtxResumeAt) > 1.0) {
          this.lastCtxResumeAt = timestampSeconds;
          this.ctx.resume().catch(() => {});
        }
        if (t > 0.6) {
          const workerSilentFor = this.lastNonZeroWorkerAt > 0
            ? (timestampSeconds - this.lastNonZeroWorkerAt)
            : (this.lastWorkerMsgAt > 0 ? (timestampSeconds - this.lastWorkerMsgAt) + 1.5 : 1.5);
          if (!this.pcmSyncActive && (!this.workletReady || workerSilentFor > 1.35)) {
            this.ensureDecodedPcmSync();
          }
        }
        if (this.pcmSyncActive) {
          const pcmMsg = this.sampleDecodedPcmFrame(t);
          if (pcmMsg) return pcmMsg;
        }
      }

      // Primary path: AudioWorklet -> DSP Worker running compiled C++ muse-dsp.wasm (187.5 Hz)
      // Interpolate smoothly across timestamped hops so every display VSync (60-240 Hz) gets
      // continuous, jitter-free frames without 10ms WASAPI burst stair-stepping.
      if (this.workletReady) {
        const q = this.hopQueue;
        const outBuf = this.outBandsBuffers[this.outBufIdx ^= 1];
        if (q.length > 0 && this.clockOffsetSec !== null) {
          const playSec = timestampSeconds + this.clockOffsetSec;
          const prevPlaySec = this.lastPlayheadAudioSec;
          this.lastPlayheadAudioSec = playSec;

          // Advance queue to the bracketing pair [lo, hi] around playSec while preserving peak beat/onset pulses
          let beat = 0;
          let onset = 0;
          while (q.length > 2 && q[1].audioTimeSec <= playSec) {
            const dropped = q.shift();
            if (prevPlaySec < 0 || dropped.audioTimeSec >= prevPlaySec) {
              if (dropped.beatPulse > beat) beat = dropped.beatPulse;
              if (dropped.onsetPulse > onset) onset = dropped.onsetPulse;
            }
          }

          let a = q[0];
          let b = q.length > 1 ? q[1] : q[0];
          let frac = 0;
          if (b !== a) {
            const span = b.audioTimeSec - a.audioTimeSec;
            frac = span > 1e-6 ? clamp((playSec - a.audioTimeSec) / span, 0, 1) : 1;
          }

          const len = a.bands.length;
          if (outBuf.length !== len) outBuf.length = len;
          if (frac <= 0.001 || b === a) {
            for (let i = 0; i < len; i++) outBuf[i] = a.bands[i];
          } else if (frac >= 0.999) {
            for (let i = 0; i < len; i++) outBuf[i] = b.bands[i];
          } else {
            for (let i = 0; i < len; i++) {
              outBuf[i] = a.bands[i] + (b.bands[i] - a.bands[i]) * frac;
            }
          }

          const interpBeat = a.beatPulse + (b.beatPulse - a.beatPulse) * frac;
          const interpOnset = a.onsetPulse + (b.onsetPulse - a.onsetPulse) * frac;
          beat = Math.max(beat, interpBeat);
          onset = Math.max(onset, interpOnset);
          this.lastSentWorkerSeq = this.workerSeq;
          this.lastWorkerSentAt = timestampSeconds;

          return {
            type: 'audio',
            version: 1,
            source: 'mix',
            streamId: this.currentStreamId,
            timeSeconds: t,
            bands: outBuf,
            beatPulse: beat,
            onsetPulse: onset,
            fresh: true
          };
        }

        const isFresh = this.workerSeq !== this.lastSentWorkerSeq || (timestampSeconds - this.lastWorkerSentAt) >= 0.08;
        if (isFresh) {
          this.lastSentWorkerSeq = this.workerSeq;
          this.lastWorkerSentAt = timestampSeconds;
        }
        if (outBuf.length !== this.workerBands.length) outBuf.length = this.workerBands.length;
        for (let i = 0; i < this.workerBands.length; i++) outBuf[i] = this.workerBands[i];
        return {
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: this.currentStreamId,
          timeSeconds: t,
          bands: outBuf,
          beatPulse: this.workerBeatPulse,
          onsetPulse: this.workerOnsetPulse,
          fresh: isFresh
        };
      }

      // Fallback path when AudioWorklet is unavailable: AnalyserNode -> same C++ muse-dsp.wasm
      if (!this.analyserL || !this.analyserR || !this.fallbackWasmMod || !this.fallbackWasmHandle) {
        return {
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: this.currentStreamId,
          timeSeconds: t,
          bands: this.zeroBands,
          beatPulse: 0,
          onsetPulse: 0,
          fresh: true
        };
      }
      this.analyserL.getFloatTimeDomainData(this.bufL);
      this.analyserR.getFloatTimeDomainData(this.bufR);
      const sig = `${this.bufL[HISTORY_SIZE - 1]}_${this.bufL[HISTORY_SIZE - 64]}_${this.bufL[HISTORY_SIZE - 257]}_${this.bufR[HISTORY_SIZE - 1]}`;
      if (this.cachedFallback && sig === this.lastSampleSig) {
        return {
          type: 'audio',
          version: 1,
          source: 'mix',
          streamId: this.currentStreamId,
          timeSeconds: t,
          bands: this.cachedFallback.bands,
          beatPulse: this.cachedFallback.beatPulse,
          onsetPulse: this.cachedFallback.onsetPulse,
          fresh: false
        };
      }
      this.lastSampleSig = sig;
      const mod = this.fallbackWasmMod;
      const h = this.fallbackWasmHandle;
      mod.HEAPF32.set(this.bufL.subarray(HISTORY_SIZE - HOP_SIZE, HISTORY_SIZE), this.fallbackPtrL >> 2);
      mod.HEAPF32.set(this.bufR.subarray(HISTORY_SIZE - HOP_SIZE, HISTORY_SIZE), this.fallbackPtrR >> 2);
      mod._muse_wasm_push_planar(h, this.fallbackPtrL, this.fallbackPtrR, HOP_SIZE);
      const ptr = mod._muse_wasm_bands_f32(h) >> 2;
      for (let i = 0; i < BAND_COUNT; i++) this.fallbackBands[i] = mod.HEAPF32[ptr + i];
      this.cachedFallback = {
        bands: this.fallbackBands,
        beatPulse: mod._muse_wasm_beat_pulse(h),
        onsetPulse: mod._muse_wasm_onset_pulse(h)
      };
      return {
        type: 'audio',
        version: 1,
        source: 'mix',
        streamId: this.currentStreamId,
        timeSeconds: t,
        bands: this.cachedFallback.bands,
        beatPulse: this.cachedFallback.beatPulse,
        onsetPulse: this.cachedFallback.onsetPulse,
        fresh: true
      };
    }

    // Exact hop-by-hop offline analysis using the compiled C++ muse-dsp.wasm engine
    async analyzeOffline(audioBuffer, startSec, endSec, fps, wallpaperSettings = null) {
      const mod = await loadMainWasmModule();
      const sr = audioBuffer.sampleRate;
      const chL = audioBuffer.getChannelData(0);
      const chR = audioBuffer.numberOfChannels > 1 ? audioBuffer.getChannelData(1) : chL;
      const cfg = {...this.analysisConfig, ...extractAnalysisPatch(wallpaperSettings)};

      const handle = mod._muse_wasm_create(sr, 2, BAND_COUNT);
      const ptrL = mod._malloc(HOP_SIZE * 4);
      const ptrR = mod._malloc(HOP_SIZE * 4);
      try {
        mod._muse_wasm_configure(
          handle,
          cfg.adapt ? 1 : 0,
          cfg.gainDb,
          cfg.bandwidthOffset,
          cfg.peakWidth,
          cfg.contrast,
          cfg.valleyFloor,
          cfg.toneWeight
        );

        const duration = Math.max(0.1, endSec - startSec);
        const frameCount = Math.max(1, Math.round(duration * fps));
        const dt = 1 / fps;
        const frames = new Array(frameCount);

        const warmupStartSec = Math.max(0, startSec - 3.0);
        let cursor = Math.floor(warmupStartSec * sr);

        for (let f = 0; f < frameCount; f++) {
          const t = startSec + f * dt;
          const targetSample = Math.min(audioBuffer.length, Math.max(FFT_SIZE, Math.floor(t * sr)));
          while (cursor < targetSample) {
            const step = Math.min(HOP_SIZE, targetSample - cursor);
            mod.HEAPF32.set(chL.subarray(cursor, cursor + step), ptrL >> 2);
            mod.HEAPF32.set(chR.subarray(cursor, cursor + step), ptrR >> 2);
            mod._muse_wasm_push_planar(handle, ptrL, ptrR, step);
            cursor += step;
          }
          const bandsPtr = mod._muse_wasm_bands_f32(handle) >> 2;
          const bands = new Array(BAND_COUNT);
          for (let i = 0; i < BAND_COUNT; i++) bands[i] = mod.HEAPF32[bandsPtr + i];
          frames[f] = {
            timeSeconds: t,
            bands,
            beatPulse: mod._muse_wasm_beat_pulse(handle),
            onsetPulse: mod._muse_wasm_onset_pulse(handle)
          };
        }
        return frames;
      } finally {
        mod._muse_wasm_destroy(handle);
        mod._free(ptrL);
        mod._free(ptrR);
      }
    }
  }

  window.museWebAudio = Object.freeze({
    MuseWebAudioEngine,
    loadMainWasmModule,
    syntheticFrame,
    parseAudioTags,
    parseFilenameMeta,
    extractAnalysisPatch
  });
})();
