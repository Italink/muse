export const BAND_COUNT = 64;
export const VOCAL_BAND_COUNT = 256;
export const FRAME_SCHEMA_VERSION = 2;
export const MAX_LIGHT_PULSES = 12;
export const BGM_STEMS = Object.freeze(['drums', 'bass', 'other']);
export const ARC_STEM_PRESETS = Object.freeze([
  {id: 'drums', label: 'Drums · 鼓'}, {id: 'bass', label: 'Bass · 贝斯'},
  {id: 'other', label: 'Other · 其他乐器'}, {id: 'off', label: '停止驱动'},
]);
const blankTrack = (bandCount = BAND_COUNT) => ({streamId: 0, epoch: 0, ready: false, audioTime: 0, sampleRate: 0,
  features: {requested: 0, ready: 0}, heights: new Float32Array(bandCount),
  frequenciesHz: new Float32Array(bandCount), rmsDbfs: -120, onset: 0, accent: 0,
  counts: {onset: 0, accent: 0, beat: 0}, beat: {bpm: 0, phase: 0, confidence: 0, valid: false}});
export function emptyFrame(streamId = 0) {
  return {...blankTrack(VOCAL_BAND_COUNT), schemaVersion: FRAME_SCHEMA_VERSION, streamId,
    separation: {state: 'stopped', ready: false, generation: 0, error: ''},
    stems: Object.fromEntries([...BGM_STEMS, 'vocals'].map(id => [id, blankTrack(id === 'vocals' ? VOCAL_BAND_COUNT : BAND_COUNT)]))};
}

// Legacy browser analysis remains explicitly marked as an unseparated mixture.
export function decodeFrame(values, sampleRate, streamId) {
  if (values.length !== BAND_COUNT + 17 || !values.every(Number.isFinite)) throw new Error('Invalid analyzer frame');
  const frame = emptyFrame(streamId), n = BAND_COUNT;
  frame.backend = 'wasm-mixture'; frame.audioTime = values[n + 1]; frame.sampleRate = sampleRate;
  frame.mixture = {...blankTrack(), heights: Float32Array.from(values.slice(0, BAND_COUNT)), rmsDbfs: values[n + 2]};
  return frame;
}
function decodeTrack(value, bandCount) {
  const arrays = [value?.heights, value?.frequenciesHz];
  const numbers = [value?.streamId, value?.epoch, value?.audioTime, value?.sampleRate, value?.rmsDbfs,
    value?.onset, value?.accent, value?.features?.requested, value?.features?.ready,
    value?.counts?.onset, value?.counts?.accent, value?.counts?.beat,
    value?.beat?.bpm, value?.beat?.phase, value?.beat?.confidence];
  if (arrays.some(a => !Array.isArray(a) || a.length !== bandCount || !a.every(Number.isFinite)) || !numbers.every(Number.isFinite))
    throw new Error('Invalid native stem analysis');
  return {...value, heights: Float32Array.from(value.heights), frequenciesHz: Float32Array.from(value.frequenciesHz),
    ready: value.ready === true && (value.features.ready & 3) === 3};
}
export function decodeNativeFrame(value, streamId) {
  if (value.schemaVersion !== FRAME_SCHEMA_VERSION || !Number.isFinite(value.streamId) ||
      !Number.isFinite(value.separation?.generation) || typeof value.separation.state !== 'string')
    throw new Error('The native bridge needs the stem-enabled rebuild');
  const stems = Object.fromEntries([...BGM_STEMS, 'vocals'].map(id => [id, decodeTrack(value.stems?.[id], id === 'vocals' ? VOCAL_BAND_COUNT : BAND_COUNT)]));
  const separated = value.separation.ready === true && ['running', 'silent'].includes(value.separation.state);
  for (const track of Object.values(stems)) track.ready &&= separated && track.streamId === value.streamId;
  const vocals = stems.vocals;
  return {...emptyFrame(streamId), streamId, nativeStreamId: value.streamId, backend: 'native-stems', stems,
    separation: {...value.separation}, ready: separated && Object.values(stems).every(track => track.ready),
    audioTime: Math.max(...Object.values(stems).map(track => track.audioTime)), sampleRate: vocals.sampleRate,
    heights: vocals.ready ? vocals.heights : new Float32Array(VOCAL_BAND_COUNT), frequenciesHz: vocals.frequenciesHz,
    rmsDbfs: vocals.ready ? vocals.rmsDbfs : -120, beat: stems.drums.beat,
    outputDeviceId: value.deviceId ?? ''};
}
const amplitude = frame => frame.rmsDbfs <= -90 ? 0 : Math.pow(10, frame.rmsDbfs / 20);
class StemResponse {
  constructor() {this.reset();}
  reset() {
    this.frame = blankTrack(); this.receivedAt = -Infinity;
    this.reference = .04; this.recentPeak = 0; this.level = 0; this.movement = 0;
    this.spectrumBed = new Float32Array(BAND_COUNT); this.risingSpectrum = new Float32Array(BAND_COUNT);
    this.lightDrive = new Float32Array(BAND_COUNT); this.pulses = new Array(MAX_LIGHT_PULSES).fill(null);
    this.pulseCount = 0; this.lastImpulseTime = -Infinity; this.charge = 0;
  }
  invalidate() {
    this.frame = blankTrack(); this.receivedAt = -Infinity;
    this.spectrumBed.fill(0); this.risingSpectrum.fill(0); this.lightDrive.fill(0);
    this.pulses.fill(null); this.pulseCount = 0; this.lastImpulseTime = -Infinity;
  }
  receive(frame, now) {
    const previous = this.frame;
    const continuous = previous.ready && frame.streamId === previous.streamId && frame.epoch === previous.epoch && frame.audioTime >= previous.audioTime;
    if (!frame.ready || !continuous) this.invalidate();
    if (!frame.ready) return;
    if (frame.audioTime === this.frame.audioTime && this.frame.ready) return;
    this.frame = frame; this.receivedAt = now;
    const dt = continuous ? Math.max(0, Math.min(.1, frame.audioTime - previous.audioTime)) : 1 / 60, energy = amplitude(frame);
    this.recentPeak = Math.max(energy, this.recentPeak * Math.exp(-dt / .4));
    this.reference += (energy - this.reference) * (1 - Math.exp(-dt / (energy > this.reference ? 2 : 5)));
    const onset = continuous && (frame.features.ready & 8) !== 0 && frame.counts.onset > previous.counts.onset;
    const accent = continuous && (frame.features.ready & 16) !== 0 && frame.counts.accent > previous.counts.accent;
    const audible = energy > Math.max(.00003, this.recentPeak * .16);
    for (let i = 0; i < BAND_COUNT; ++i) {
      const rise = Math.max(0, frame.heights[i] - this.spectrumBed[i]);
      this.risingSpectrum[i] = rise * 1.8 + frame.heights[i] * .08;
      this.spectrumBed[i] += (frame.heights[i] - this.spectrumBed[i]) * (1 - Math.exp(-dt / .18));
    }
    const loudness = Math.pow(Math.min(1.8, energy / Math.max(.035, this.reference)), .65);
    if (audible && (onset || accent) && frame.audioTime - this.lastImpulseTime > .075) {
      const slot = this.pulseCount++ % MAX_LIGHT_PULSES;
      this.pulses[slot] = {born: now, strength: (.15 + .85 * loudness) * (accent ? 1.15 : .8),
        accented: accent, bands: new Float32Array(BAND_COUNT)};
      this.lastImpulseTime = frame.audioTime;
    } else if (audible && accent && this.pulseCount && frame.audioTime - this.lastImpulseTime < .075) {
      this.pulses[(this.pulseCount - 1) % MAX_LIGHT_PULSES].accented = true;
    }
    const pulse = this.pulses[(this.pulseCount - 1) % MAX_LIGHT_PULSES];
    if (pulse && now - pulse.born < .055) {
      for (let i = 0; i < BAND_COUNT; ++i) pulse.bands[i] = Math.max(pulse.bands[i], this.risingSpectrum[i]);
      pulse.strength = Math.max(pulse.strength, (.15 + .85 * loudness) * (pulse.accented ? 1.15 : .8));
    }
  }
  update(dt, now) {
    this.live = this.frame.ready && now - this.receivedAt < .2;
    const energy = this.live ? amplitude(this.frame) : 0;
    const target = energy > .00003 ? Math.min(1, energy / Math.max(.035, this.reference) * .55) : 0;
    this.level += (target - this.level) * (1 - Math.exp(-dt / (target > this.level ? .025 : .17)));
    this.lightDrive.fill(0); this.charge = this.motionImpulse = this.lightImpulse = 0;
    for (const pulse of this.pulses) {
      if (!pulse) continue;
      const age = Math.max(0, now - pulse.born);
      this.charge += pulse.strength * .65 * Math.exp(-age / .75);
      if (age < .6) this.motionImpulse += pulse.strength * (1 - Math.exp(-age / .006)) * Math.exp(-age / .095);
      if (age < .9) {
        this.lightImpulse += pulse.strength * (1 - Math.exp(-age / .004)) * Math.exp(-age / .16);
        const envelope = (1 - Math.exp(-age / .004)) * Math.exp(-age / .24) * Math.min(1, (.9 - age) / .35);
        const maximum = Math.max(.001, ...pulse.bands);
        for (let i = 0; i < BAND_COUNT; ++i) this.lightDrive[i] += pulse.strength * Math.pow(pulse.bands[i] / maximum, 1.2) * envelope;
      }
    }
    const broad = Math.max(...this.lightDrive) * .15;
    for (let i = 0; i < BAND_COUNT; ++i) this.lightDrive[i] = this.lightDrive[i] * .85 + broad + (this.live ? this.frame.heights[i] * this.level * .1 : 0);
    let power = 0;
    for (const height of this.frame.heights) power += height * height;
    const movement = this.live && energy > .00003 ? Math.min(1, Math.max(0, (Math.sqrt(power / BAND_COUNT) - .035) * 1.8)) : 0;
    this.movement ??= 0;
    this.movement += (movement - this.movement) * (1 - Math.exp(-dt / (movement > this.movement ? .04 : .18)));
  }
}
export class VisualResponse {
  constructor() {this.bindings = [...BGM_STEMS]; this.historyRevision = 0; this.reset();}
  setArcBinding(group, id) {
    if (!Number.isInteger(group) || group < 0 || group > 2 || !ARC_STEM_PRESETS.some(p => p.id === id)) throw new Error('Invalid arc stem binding');
    this.bindings[group] = id; this.arcPhases[group] = 0; ++this.historyRevision;
  }
  reset() {
    this.frame = emptyFrame(); this.receivedAt = -Infinity; this.vocalTime = undefined; this.trackKey = '';
    this.tracks = Object.fromEntries(BGM_STEMS.map(id => [id, new StemResponse()]));
    this.heights = new Float32Array(VOCAL_BAND_COUNT); this.electricTexture = new Float32Array(BAND_COUNT * 3);
    this.level = [0, 0, 0, 0]; this.arcLevels = new Float32Array(3); this.arcPhases = new Float32Array(3);
    this.flowTime ??= 7; this.flowDrive = this.flowVelocity = this.charge = this.pulseCount = 0;
    this.pulseData = new Float32Array(MAX_LIGHT_PULSES * 4); this.exposure = .28; ++this.historyRevision;
  }
  receive(frame, now) {
    const key = String(frame.streamId);
    if (key !== this.trackKey) {this.reset(); this.trackKey = key;}
    const vocals = frame.stems?.vocals;
    if (vocals?.epoch !== this.frame.stems?.vocals.epoch || vocals?.ready !== this.frame.stems?.vocals.ready) {
      this.heights.fill(0); this.vocalTime = undefined; this.receivedAt = -Infinity;
    }
    this.frame = frame;
    if (frame.stems?.vocals.ready && frame.stems.vocals.audioTime !== this.vocalTime) {
      this.receivedAt = now; this.vocalTime = frame.stems.vocals.audioTime;
    }
    for (const id of BGM_STEMS) this.tracks[id].receive(frame.stems?.[id] ?? blankTrack(), now);
  }
  update(dt, now, motionScale = 1) {
    for (const track of Object.values(this.tracks)) track.update(dt, now);
    this.charge = this.pulseCount = 0;
    let sustained = 0, motionImpulse = 0, lightImpulse = 0;
    for (let group = 0; group < 3; ++group) {
      const track = this.tracks[this.bindings[group]], offset = group * BAND_COUNT;
      this.arcLevels[group] = track?.movement ?? 0; this.level[group] = track?.level ?? 0;
      this.arcPhases[group] += Math.min(dt, .05) * this.arcLevels[group] * 1.6 * Math.max(0, motionScale);
      this.electricTexture.fill(0, offset, offset + BAND_COUNT);
      if (!track) continue;
      this.electricTexture.set(track.lightDrive, offset); this.charge = Math.max(this.charge, track.charge);
      sustained = Math.max(sustained, track.level);
      motionImpulse = Math.max(motionImpulse, track.motionImpulse * (this.bindings[group] === 'drums' ? 1 : .65));
      lightImpulse = Math.max(lightImpulse, track.lightImpulse); this.pulseCount += track.pulseCount;
    }
    const live = Object.values(this.tracks).some(track => track.live);
    const impact = live ? Math.max(...Object.values(this.tracks).map(t => t.live ? t.frame.accent : 0)) : 0;
    this.level[3] += (impact - this.level[3]) * (1 - Math.exp(-dt / (impact > this.level[3] ? .012 : .12)));
    const exposureTarget = Math.min(1.25, .28 + (live ? .12 * sustained + .75 * Math.min(1.4, lightImpulse) : 0));
    const exposureStep = (exposureTarget - this.exposure) * (1 - Math.exp(-dt / (exposureTarget > this.exposure ? .04 : .18)));
    const exposureLimit = 4 * Math.min(dt, .05);
    this.exposure += Math.max(-exposureLimit, Math.min(exposureLimit, exposureStep));
    const flowTarget = live ? .28 * sustained + 1.8 * Math.min(2.5, motionImpulse) : 0;
    this.flowDrive += (flowTarget - this.flowDrive) * (1 - Math.exp(-dt / (flowTarget > this.flowDrive ? .018 : .14)));
    this.flowVelocity = this.flowDrive * Math.max(0, motionScale); this.flowTime += Math.min(dt, .05) * this.flowVelocity;
    this.charge = Math.min(1, this.charge);
    const vocalLive = this.frame.stems?.vocals.ready && now - this.receivedAt < .2;
    for (let i = 0; i < this.heights.length; ++i) this.heights[i] = vocalLive ? this.frame.stems.vocals.heights[i] : this.heights[i] * Math.exp(-dt / .045);
    return this;
  }
}
