import assert from 'node:assert/strict';
import {BGM_STEMS, BAND_COUNT, VOCAL_BAND_COUNT, VisualResponse, decodeNativeFrame} from './audio-frame.mjs';

export function stemFixture({active = [], vocals = 0, time = .1, epoch = 1, state = 'running', generation = 1, strength = .2} = {}) {
  const stems = Object.fromEntries([...BGM_STEMS, 'vocals'].map(id => {
    const value = id === 'vocals' ? vocals : active.includes(id) ? strength : 0;
    const bandCount = id === 'vocals' ? VOCAL_BAND_COUNT : BAND_COUNT;
    return [id, {streamId: 17, epoch, ready: true, audioTime: time, sampleRate: 44100,
      heights: Array.from({length: bandCount}, (_, i) => value ? .3 + value * (1 + i % 5) : 0),
      frequenciesHz: Array.from({length: bandCount}, (_, i) => 40 * (300 ** ((i + .5) / bandCount))),
      rmsDbfs: value ? 20 * Math.log10(value) : -120, features: {requested: id === 'vocals' ? 3 : 59, ready: id === 'vocals' ? 3 : 59},
      onset: value ? .8 : 0, accent: value ? .9 : 0, counts: {onset: value ? Math.ceil(time * 5) : 0, accent: value ? Math.ceil(time * 5) : 0, beat: 0},
      beat: {bpm: 0, phase: 0, confidence: 0, valid: false}}];
  }));
  return {schemaVersion: 2, streamId: 17, ready: true, stems,
    separation: {state, ready: state === 'running' || state === 'silent', generation, error: ''}};
}
const run = options => {
  const response = new VisualResponse();
  for (let n = 1; n <= 120; ++n) {
    const time = n / 60;
    response.receive(decodeNativeFrame(stemFixture({...options, time}), 1), time);
    response.update(1 / 60, time);
  }
  return response;
};
if (process.argv[1]?.endsWith('verify-stems.mjs')) {
  const quiet = run({}), vocals = run({vocals: .3});
  assert.ok(Math.max(...vocals.heights) > .5);
  assert.deepEqual(vocals.arcPhases, quiet.arcPhases, 'Vocals must not move BGM arcs');
  assert.equal(vocals.flowTime, quiet.flowTime, 'Vocals must not advance the background clock');
  assert.equal(vocals.exposure, quiet.exposure, 'Vocals must not flash the background');
  assert.deepEqual(vocals.electricTexture, quiet.electricTexture);
  for (const [index, id] of BGM_STEMS.entries()) {
    const scene = run({active: [id]});
    scene.arcPhases.forEach((value, group) => group === index ? assert.ok(value > .2) : assert.equal(value, 0));
    assert.equal(Math.max(...scene.heights), 0, 'BGM must not appear in the vocal spectrum');
    assert.ok(scene.flowTime > quiet.flowTime); assert.ok(scene.exposure > quiet.exposure);
    const withVocals = run({active: [id], vocals: .4});
    assert.deepEqual(scene.electricTexture, withVocals.electricTexture);
    assert.deepEqual(scene.arcPhases, withVocals.arcPhases);
    assert.equal(scene.flowTime, withVocals.flowTime); assert.equal(scene.exposure, withVocals.exposure);
  }
  const strong = run({active: ['drums'], strength: .5}), weak = run({active: ['drums'], strength: .025});
  assert.ok(strong.flowTime > weak.flowTime, 'BGM dynamics must remain visible');
  const scene = run({active: [...BGM_STEMS], vocals: .3});
  for (const state of ['warming', 'failed', 'waiting']) {
    scene.receive(decodeNativeFrame(stemFixture({active: [...BGM_STEMS], vocals: .5, state, time: 3}), 1), 3);
    scene.update(.016, 3);
    assert.equal(Math.max(...scene.heights), 0); assert.equal(Math.max(...scene.electricTexture), 0);
  }
  scene.receive(decodeNativeFrame(stemFixture({active: ['drums'], vocals: .3, time: 4}), 1), 4); scene.update(.016, 4);
  const oldRevision = scene.historyRevision;
  scene.receive(decodeNativeFrame(stemFixture({epoch: 2, time: 4.1}), 1), 4.1); scene.update(.016, 4.1);
  assert.equal(scene.historyRevision, oldRevision, 'Internal epochs must preserve the continuous source history'); assert.equal(scene.pulseCount, 0); assert.equal(Math.max(...scene.heights), 0);
  const wrongStream = stemFixture({active: [...BGM_STEMS], vocals: .5}); wrongStream.streamId = 18;
  assert.equal(decodeNativeFrame(wrongStream, 1).ready, false);
  assert.equal(Math.max(...decodeNativeFrame(wrongStream, 1).heights), 0);
  assert.throws(() => decodeNativeFrame({schemaVersion: 1}, 1));
  const raw = stemFixture({vocals: .4}), decoded = decodeNativeFrame(raw, 1), direct = new VisualResponse();
  direct.receive(decoded, .1); direct.update(.016, .1);
  assert.deepEqual([...direct.heights], [...decoded.stems.vocals.heights], 'Vocal heights must have no extra frontend smoothing');
  const before = strong.flowTime;
  for (let n = 1; n <= 240; ++n) strong.update(1 / 60, 2 + n / 60);
  const settled = strong.flowTime;
  for (let n = 1; n <= 60; ++n) strong.update(1 / 60, 6 + n / 60);
  assert.ok(settled > before); assert.ok(strong.flowTime - settled < .00001, 'Stale BGM must stop driving movement');
  console.log('Stem routing, vocal isolation, dynamic response, readiness, epochs and stale-input checks passed');
}
