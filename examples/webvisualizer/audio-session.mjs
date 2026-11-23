import {decodeFrame, decodeNativeFrame, emptyFrame} from './audio-frame.mjs';
import {connectNative} from './native-source.mjs';

function exampleBuffer(context) {
  const rate = context.sampleRate, duration = 16, buffer = context.createBuffer(2, rate * duration, rate);
  const left = buffer.getChannelData(0), right = buffer.getChannelData(1);
  const roots = [65.406, 51.913, 77.782, 58.270], notes = [0, 7, 12, 15, 19, 15, 12, 7];
  let random = 0x197a4e12;
  for (let n = 0; n < left.length; ++n) {
    const t = n / rate, beat = Math.floor(t * 2), p = t % .5, hatTime = t % .125;
    const root = roots[Math.floor(beat / 8) % roots.length];
    random ^= random << 13; random ^= random >>> 17; random ^= random << 5;
    const noise = (random >>> 0) / 4294967296 * 2 - 1;
    const kickLevel = beat % 4 === 0 ? .42 : beat % 2 ? .12 : .26;
    const kick = kickLevel * Math.exp(-p / .055) * Math.sin(2 * Math.PI * (48 * p + 2.8 * (1 - Math.exp(-p / .025))));
    const snare = t >= 4 && (beat % 4 === 1 || beat % 4 === 3) ? .13 * noise * Math.exp(-p / .055) : 0;
    const hat = t >= 8 ? .036 * noise * Math.exp(-hatTime / .014) : 0;
    const bass = t >= 4 ? .09 * Math.sin(2 * Math.PI * root * t) * Math.exp(-p / .23) : 0;
    const arpTime = t % .25, frequency = root * Math.pow(2, notes[Math.floor(t * 4) % 8] / 12) * 2;
    const arp = t >= 4 ? .05 * Math.sin(2 * Math.PI * frequency * arpTime) * Math.exp(-arpTime / .12) : 0;
    const fade = t >= 12 ? 0 : Math.min(1, t / .015, (12 - t) / .015);
    left[n] = (kick + snare + hat + bass + arp) * fade;
    right[n] = (kick + snare + hat * .8 + bass + arp * .75) * fade;
  }
  return buffer;
}

export class AudioSession {
  constructor({onFrame, onState, onError, onMedia = () => {}}) {
    this.onFrame = onFrame;
    this.onState = onState;
    this.onError = onError;
    this.onMedia = onMedia;
    this.session = null;
    this.streamSequence = 0;
    this.volume = .65;
  }
  async start(kind, file) {
    if (kind !== 'native') throw new Error('声部模式需要 C++ 系统输出。请在播放器中播放音乐，再连接系统输出。');
    const previous = this.session;
    const s = {kind, name: kind === 'native' ? '系统输出 · 正在连接' : kind === 'file' ? file.name : kind === 'example' ? '示例节奏 · 强弱与停顿' : '共享声音',
      streamId: ++this.streamSequence, context: kind === 'native' ? null : new AudioContext({latencyHint: 'interactive'}),
      abort: new AbortController(), paused: false, state: 'loading'};
    s.deviceId = kind === 'native' ? String(file ?? '') : '';
    this.session = s;
    // Start permission-sensitive operations before the first await.
    const resume = s.context ? s.context.resume().then(() => null, error => error) : Promise.resolve(null);
    this.onFrame(emptyFrame(s.streamId));
    this.report(s, 'loading');
    try {
      const capture = kind === 'shared' ? navigator.mediaDevices.getDisplayMedia({video: true, audio: true, systemAudio: 'include'})
        .then(stream => {
          if (this.session !== s) {stream.getTracks().forEach(track => track.stop()); return {cancelled: true};}
          s.stream = stream;
          return {stream};
        }, error => ({error})) : null;
      await this.dispose(previous);
      const resumeError = await resume;
      if (resumeError) throw resumeError;
      if (capture) {
        const result = await capture;
        if (result.cancelled) return;
        if (result.error) throw result.error;
        if (!s.stream.getAudioTracks().length) throw new Error('所选共享来源没有声音。请重新选择来源并勾选“共享音频”。');
        s.stream.getTracks().forEach(track => track.addEventListener('ended', () => {
          if (this.session === s) this.stop('ended');
        }));
      }
      if (this.session !== s) return;
      if (kind === 'native') {this.openNative(s);return;}
      let variant = 'wasm-simd';
      const fetchBinary = async name => {
        const response = await fetch(new URL(`../assets/${name}/spectrum-bench.wasm`, import.meta.url), {signal: s.abort.signal});
        if (!response.ok) throw new Error('未找到 WASM 产物，请先运行 examples/webbenchmark/build.ps1。');
        return response.arrayBuffer();
      };
      let binary = await fetchBinary(variant);
      if (!WebAssembly.validate(binary)) {variant = 'wasm-scalar'; binary = await fetchBinary(variant);}
      await s.context.audioWorklet.addModule(new URL('./audio-worklet.mjs', import.meta.url));
      if (this.session !== s) return;
      s.variant = variant;
      s.node = new AudioWorkletNode(s.context, 'spectrum-visualizer', {numberOfInputs: 1, numberOfOutputs: 1,
        channelCount: 2, channelCountMode: 'explicit', outputChannelCount: [2],
        processorOptions: {binary, variant, silent: kind === 'shared', streamId: s.streamId}});
      await new Promise((resolve, reject) => {
        let ready = false;
        const timeout = setTimeout(() => reject(new Error('音频分析器初始化超时。')), 15000);
        s.cancelReady = () => {clearTimeout(timeout); reject(new DOMException('Audio stopped', 'AbortError'));};
        s.node.onprocessorerror = () => {
          const error = new Error('音频分析器运行失败，请重新打开音频。');
          if (!ready) {clearTimeout(timeout); reject(error);} else this.fail(s, error);
        };
        s.node.port.onmessage = ({data}) => {
          if (this.session !== s) return;
          if (data.type === 'ready') {ready = true; clearTimeout(timeout); s.cancelReady = null; resolve();}
          if (data.type === 'error') {
            const error = new Error(`音频分析失败：${data.message}`);
            if (!ready) {clearTimeout(timeout); reject(error);} else this.fail(s, error);
          }
          if (data.type === 'frame' && data.streamId === s.streamId) {
            try {this.onFrame(decodeFrame(data.values, s.context.sampleRate, s.streamId));}
            catch (error) {this.fail(s, error);}
          }
        };
      });
      if (this.session !== s) return;
      s.gain = s.context.createGain();
      s.gain.gain.value = this.volume;
      s.node.connect(s.gain).connect(s.context.destination);
      if (kind === 'file') {
        s.url = URL.createObjectURL(file);
        s.media = new Audio();
        s.media.preload = 'auto';
        s.media.src = s.url;
        s.media.addEventListener('ended', () => {if (this.session === s) this.stop('ended');});
        s.media.addEventListener('error', () => this.fail(s, new Error('浏览器无法解码这份音频，请尝试 MP3、WAV、Ogg 或 FLAC。')));
        s.media.addEventListener('seeking', () => {
          if (this.session !== s) return;
          s.streamId = ++this.streamSequence;
          s.node.port.postMessage({type: 'reset', streamId: s.streamId});
          this.onFrame(emptyFrame(s.streamId));
        });
        s.source = s.context.createMediaElementSource(s.media);
        s.source.connect(s.node);
        await s.media.play();
      } else if (kind === 'example') {
        s.source = s.context.createBufferSource();
        s.source.buffer = exampleBuffer(s.context);
        s.source.loop = true;
        s.source.connect(s.node);
        s.startedAt = s.context.currentTime;
        s.source.start();
      } else {
        s.source = s.context.createMediaStreamSource(new MediaStream(s.stream.getAudioTracks()));
        s.source.connect(s.node);
      }
      if (this.session === s) this.report(s, 'playing');
    } catch (error) {
      if (this.session === s) await this.fail(s, error);
    } finally {
      if (this.session !== s) await this.dispose(s);
    }
  }
  report(s, state) {
    s.state = state;
    this.onState({state, kind: s.kind, name: s.name, variant: s.variant});
  }
  openNative(s) {
    s.variant='native';
    s.connection=connectNative({deviceId:s.deviceId,
      onFrame:value=>{
        if(this.session!==s)return;
        if(s.nativeClock!==undefined&&s.nativeClock!==value.streamId)s.streamId=++this.streamSequence;
        s.nativeClock=value.streamId;
        this.onFrame(decodeNativeFrame(value,s.streamId));
        if(s.state!=='playing'){s.name=value.name||'系统默认输出';this.report(s,'playing');}
      },
      onMedia:value=>{if(this.session===s)this.onMedia(value);},
      onError:error=>this.fail(s,error),
    });
  }
  async fail(s, error) {
    if (this.session !== s) return;
    this.session = null;
    const sequence = ++this.streamSequence;
    await this.dispose(s);
    if (this.session || this.streamSequence !== sequence) return;
    this.onFrame(emptyFrame(sequence));
    this.report(s, 'error');
    if (error.name !== 'AbortError') this.onError(error.name === 'NotAllowedError' ? '共享已取消或没有获得权限，可重新选择共享声音。' : error.message);
  }
  async stop(state = 'stopped') {
    const s = this.session;
    this.session = null;
    const sequence = ++this.streamSequence;
    this.onFrame(emptyFrame(sequence));
    if (s) await this.dispose(s);
    if (!this.session && this.streamSequence === sequence) this.onState({state, kind: s?.kind ?? null, name: s?.name ?? ''});
  }
  async togglePause() {
    const s = this.session;
    if (!s || s.state === 'loading' || s.changingPlayback) return;
    s.changingPlayback = true;
    try {
      if (!s.paused) {
        if(s.kind==='native'){
          s.connection.close();s.paused=true;this.report(s,'paused');return;
        }
        s.media?.pause();
        await s.context.suspend();
        if (this.session !== s) return;
        s.paused = true;
        this.report(s, 'paused');
      } else {
        if(s.kind==='native'){
          s.streamId=++this.streamSequence;s.nativeClock=undefined;s.paused=false;
          this.onFrame(emptyFrame(s.streamId));this.report(s,'loading');this.openNative(s);return;
        }
        await s.context.resume();
        if (s.media) await s.media.play();
        if (this.session !== s) return;
        s.paused = false;
        this.report(s, 'playing');
      }
    } catch (error) {await this.fail(s, error);}
    finally {s.changingPlayback = false;}
  }
  setVolume(value) {
    this.volume = value;
    const s = this.session;
    if (s?.gain) s.gain.gain.setTargetAtTime(value, s.context.currentTime, .015);
  }
  async retryLyrics() {
    if(this.session?.kind==='native')await this.session.connection?.retryLyrics();
  }
  position() {
    const s = this.session;
    if (!s) return {position: 0, duration: 0, seekable: false};
    if (s.kind === 'native') return {position: 0, duration: 0, seekable: false};
    if (s.media) return {position: s.media.currentTime, duration: Number.isFinite(s.media.duration) ? s.media.duration : 0, seekable: true};
    if (s.source?.buffer) return {position: (s.context.currentTime - s.startedAt) % s.source.buffer.duration,
      duration: s.source.buffer.duration, seekable: false};
    return {position: s.context.currentTime, duration: 0, seekable: false};
  }
  seek(position) {
    const s = this.session;
    if (s?.media && Number.isFinite(s.media.duration)) s.media.currentTime = Math.max(0, Math.min(position, s.media.duration));
  }
  async dispose(s) {
    if (!s || s.disposing) return s?.disposing;
    s.disposing = (async () => {
      s.abort.abort();
      s.cancelReady?.();
      s.cancelReady = null;
      s.connection?.close();
      s.node?.port.postMessage({type: 'dispose'});
      s.node?.disconnect();
      try {s.source?.stop();} catch {}
      s.source?.disconnect();
      s.stream?.getTracks().forEach(track => track.stop());
      if (s.media) {s.media.pause(); s.media.removeAttribute('src'); s.media.load();}
      if (s.context && s.context.state !== 'closed') await s.context.close();
      if (s.url) URL.revokeObjectURL(s.url);
    })();
    return s.disposing;
  }
}
