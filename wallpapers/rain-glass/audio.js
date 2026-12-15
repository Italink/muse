(() => {
  'use strict';
  const clamp = value => Math.max(0, Math.min(1, Number(value) || 0));
  const softCeiling = (value, knee = 0.68) => {
    const v = Number(value) || 0;
    if (v <= 0) return 0;
    if (v <= knee) return v;
    const head = 1 - knee;
    const over = (v - knee) / head;
    return knee + head * (over / (1 + over));
  };
  const follow = (value, target, dt, attack, release) => target + (value - target) * Math.exp(-dt / (target > value ? attack : release));
  class RainGlassAudio {
    static synthetic(t) {
      const bands=Array.from({length:256},(_,i)=>{
        const p=i/255;
        return (.06+.66*Math.pow(Math.max(0,Math.sin(p*18-t/.9)),6))*(.22+.7*Math.pow(Math.sin(p*Math.PI),2));
      });
      return {streamId:'synthetic-preview',bands,beatPulse:0,onsetPulse:0};
    }
    constructor(settings) {
      this.settings = settings;
      this.bands = [];
      this.heights = new Float64Array(256);
      this.lightHeights = new Float64Array(256);
      this.lightPulse = 0;
      this.streamId = null;
      this.receivedAt = -Infinity;
      this.pendingStamp = false;
      this.energy = this.pulse = this.level = this.flux = 0;
      this.beat = this.onset = 0;
      this.active = false;
      this.spectrumDirty = true;
      this.spectrumFalling = false;
      this.spectrumAt = null;
      this.spectrumFresh = false;
      this.spectrumSettings = '';
    }
    invalidate() { this.spectrumDirty = true; }
    receive(data, now = null) {
      if (!Array.isArray(data.bands)) return;
      const bands = data.bands.slice(0, 8192).map(clamp);
      if (this.streamId !== data.streamId || this.bands.length !== bands.length || bands.some((value, i) => value !== this.bands[i])) this.spectrumDirty = true;
      if (this.streamId !== data.streamId) {
        this.heights.fill(0);
        this.lightHeights.fill(0);
        this.lightPulse = 0;
        this.energy = this.pulse = this.level = this.flux = 0;
      }
      this.streamId = data.streamId;
      this.bands = bands;
      if (Number.isFinite(now)) {
        this.receivedAt = now;
        this.pendingStamp = false;
      } else {
        this.pendingStamp = true;
      }
      this.beat = clamp(data.beatPulse);
      this.onset = clamp(data.onsetPulse);
      const level = this.bands.length ? Math.sqrt(this.bands.reduce((sum, v) => sum + v * v, 0) / this.bands.length) : 0;
      this.flux = Math.max(0, level - this.level) * 3;
      this.level = level;
    }
    step(now, dt, mode = 'realtime') {
      if (this.pendingStamp) {
        this.receivedAt = now;
        this.pendingStamp = false;
      }
      const elapsed = Math.max(0, dt);
      dt = mode === 'offline' ? elapsed : Math.min(.1, elapsed);
      const settings = this.settings;
      const count = this.heights.length;
      const fresh = mode === 'offline' ? true : now - this.receivedAt < .505;
      this.active = fresh && this.bands.length > 0;
      const n = this.active ? this.bands.length : 0;
      const unique = settings.spectrumMirror ? Math.ceil(count / 2) : count;
      const signature = [settings.spectrumMirror, settings.gain, settings.releaseMs, settings.showSpectrum].join('|');
      if (signature !== this.spectrumSettings) {this.spectrumSettings = signature; this.spectrumDirty = true;}
      if (this.spectrumDirty || this.spectrumFalling || fresh !== this.spectrumFresh) {
        const spectrumElapsed = this.spectrumAt === null ? elapsed : Math.max(0, now - this.spectrumAt);
        const decay = settings.releaseMs > 0 && fresh ? Math.exp(-Math.min(spectrumElapsed, 1) * 1000 / settings.releaseMs) : 0;
        this.spectrumAt = now;
        this.spectrumDirty = this.spectrumFalling = false;
        for (let i = 0; i < this.heights.length; i++) {
          let peak = 0;
          if (i < count && n) {
            const group = settings.spectrumMirror ? Math.floor(Math.abs(i - (count - 1) / 2)) : i;
            const low = Math.floor(group * n / unique);
            const high = Math.min(n, Math.max(low + 1, Math.floor((group + 1) * n / unique)));
            for (let j = low; j < high; j++) peak = Math.max(peak, this.bands[j]);
          }
          const target = settings.showSpectrum && i < count ? softCeiling(peak * settings.gain) : 0;
          let value = Math.max(target, this.heights[i] * decay);
          if (Math.abs(value - target) < .0001) value = target;
          this.spectrumFalling ||= value > target;
          this.heights[i] = value;
          this.lightHeights[i] = value;
        }
      }
      this.spectrumFresh = fresh;
      const energy = n ? this.level : 0;
      this.energy = follow(this.energy, energy, dt, .8, 1.8);
      const transient = n && energy > .002 ? Math.max(this.onset, this.beat * .7, this.flux) : 0;
      this.pulse = follow(this.pulse, transient, dt, .025, .24);
      this.lightPulse = follow(this.lightPulse,settings.showSpectrum?transient:0,dt,.075,.28);
      this.flux *= Math.exp(-dt / .08);
      if (!n) this.beat = this.onset = 0;
      return this;
    }
  }
  globalThis.RainGlassAudio = RainGlassAudio;
})();
