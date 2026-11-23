import assert from 'node:assert/strict';
import fs from 'node:fs';
import {VisualResponse, decodeNativeFrame} from './audio-frame.mjs';
import {stemFixture} from './verify-stems.mjs';
const trace = process.argv[2] ? JSON.parse(fs.readFileSync(process.argv[2], 'utf8')) : Array.from({length: 240}, (_, i) => {
  const time = (i + 1) / 60, unstable = time >= .8 && time < 1.8;
  const frame = stemFixture({active: ['drums'], vocals: .3, time, epoch: unstable ? 2 + Math.floor((time - .8) * 20) : time < .8 ? 1 : 30});
  for (const track of Object.values(frame.stems)) {
    track.counts = {onset: time < 2 ? 100 : 101 + Math.floor((time - 2) * 2), accent: time < 2 ? 100 : 101 + Math.floor((time - 2) * 2), beat: 0};
    if (unstable && i % 3 === 0) track.ready = false;
  }
  return {time, frame};
});
const response = new VisualResponse(); let cursor = 0, previousExposure = response.exposure, previousRevision = response.historyRevision;
let resetCount = 0, maximumResetDrop = 0, maximumStep = 0;
for (let now = 0; now <= trace.at(-1).time + .05; now += 1 / 60) {
  while (trace[cursor]?.time <= now) {
    response.receive(decodeNativeFrame(trace[cursor].frame, 1), trace[cursor].time); ++cursor;
  }
  response.update(1 / 60, now);
  if (!process.argv[2] && now < 2) assert.equal(response.pulseCount, 0, 'An existing onset count must not replay as a new accent after warm-up');
  maximumStep = Math.max(maximumStep, Math.abs(response.exposure - previousExposure));
  if (response.historyRevision !== previousRevision) {
    ++resetCount; maximumResetDrop = Math.max(maximumResetDrop, previousExposure - response.exposure);
  }
  previousExposure = response.exposure; previousRevision = response.historyRevision;
}
console.log(JSON.stringify({frames: trace.length, resetCount, maximumResetDrop, maximumStep}));
assert.ok(maximumResetDrop < .12, 'A continuous source must not flash dark when a stem analysis epoch changes');


assert.ok(maximumStep < .12, 'Fullscreen rhythmic exposure must not jump abruptly between adjacent display frames');
