import assert from 'node:assert/strict';
import {VisualResponse, decodeNativeFrame} from './audio-frame.mjs';
import {stemFixture} from './verify-stems.mjs';
const run = strength => {
  const scene = new VisualResponse(); let peak = 0, maxStep = 0, previous = 7, settling;
  for (let n = 1; n <= 300; ++n) {
    const time = n / 60, active = time >= 1 && time < 2;
    scene.receive(decodeNativeFrame(stemFixture({active:active?['drums']:[],strength,time}),1),time);
    scene.update(1/60,time);
    if (time < .8) assert.equal(scene.flowTime,7);
    peak = Math.max(peak,scene.flowVelocity); maxStep = Math.max(maxStep,scene.flowTime-previous); previous=scene.flowTime;
    if (n===240) settling=scene.flowTime;
  }
  assert.ok(scene.flowTime-settling<.0001); assert.ok(maxStep<.08);
  return {peak,time:scene.flowTime,maxStep};
};
const weak=run(.02),strong=run(.4);
assert.ok(strong.peak>weak.peak*1.3,'A stronger BGM accent must push the field faster');
assert.ok(strong.time>weak.time);
const vocals=new VisualResponse();
for(let n=1;n<=120;++n){const time=n/60;vocals.receive(decodeNativeFrame(stemFixture({vocals:.6,time}),1),time);vocals.update(1/60,time);}
assert.equal(vocals.flowTime,7,'Vocal-only input must leave the background clock stationary');
console.log(JSON.stringify({weak,strong}));console.log('BGM flow dynamics, continuous phase, quiet settling and vocal-only isolation passed');
