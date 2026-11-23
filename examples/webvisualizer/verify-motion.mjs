import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';
import {createServer, repoRoot} from '../webbenchmark/server.mjs';

const require = createRequire(import.meta.url);
const {chromium} = require(path.join(repoRoot, 'build/web-tools/node_modules/playwright'));
const directory = path.join(repoRoot, 'build/web-visualizer-check');
const server = await createServer(0);
const browser = await chromium.launch({headless: true,
  executablePath: process.env.SPECTRUM_BROWSER ?? 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'});
try {
  const page = await browser.newPage({viewport: {width: 480, height: 320}});
  await page.goto(`http://127.0.0.1:${server.address().port}/visualizer/`);
  const result = await page.evaluate(async () => {
    const [{VisualResponse}, {ShaderRenderer}, shader] = await Promise.all([
      import('./audio-frame.mjs'), import('./renderer.mjs'), fetch('./zippy-zaps.frag').then(r => r.text()),
    ]);
    const scene = new VisualResponse(), canvas = document.createElement('canvas');
    const renderer = new ShaderRenderer(canvas, shader, () => {}), gl = canvas.getContext('webgl2');
    const settings = {reactive: true, response: 1, brightness: 1, quality: 1, inspectGroup: 0, trails: 0, camera: 0, pulsing: 0};
    const read = () => {
      const pixels = new Uint8Array(canvas.width * canvas.height * 4);
      gl.readPixels(0, 0, canvas.width, canvas.height, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
      return pixels;
    };
    const mean = pixels => {
      let sum = 0;
      for (let i = 0; i < pixels.length; i += 4) sum += (.2126*pixels[i]+.7152*pixels[i+1]+.0722*pixels[i+2])/255;
      return sum / (pixels.length/4);
    };
    const difference = (a, b) => {
      let sum = 0;
      for(let i=0;i<a.length;i+=4)for(let c=0;c<3;++c)sum+=Math.abs(a[i+c]-b[i+c]);
      return sum/(a.length/4*3*255);
    };
    renderer.render(7, scene, {...settings, reactive: false});
    const reference = read();
    renderer.render(7, scene, settings);
    const before = read();
    renderer.render(7.15, scene, settings);
    const after = read(), program = gl.getParameter(gl.CURRENT_PROGRAM);
    const time = gl.getUniform(program, gl.getUniformLocation(program, 'uTime'));
    const cameraLocation = gl.getUniformLocation(program, 'uCamera');
    renderer.render(7.15, scene, {...settings, camera: 1});
    const cameraDifference = difference(after, read());
    const camera = cameraLocation ? Array.from(gl.getUniform(program, cameraLocation)) : [];
    renderer.clearHistory?.();
    renderer.render(7.15, scene, {...settings, trails: .65});
    renderer.render(7.15, scene, {...settings, trails: .65, brightness: 0}, 1/60);
    const retained = mean(read());
    for(let n=0;n<90;++n)renderer.render(7.15,scene,{...settings,trails:.65,brightness:0},1/60);
    const released = mean(read());
    renderer.render(7.15, scene, {...settings,trails:.65});
    scene.frame.streamId = 9;
    renderer.render(7.15, scene, {...settings,trails:.65,brightness:0});
    const afterSourceChange = mean(read());
    renderer.render(7.15, scene, {...settings,trails:.65});
    renderer.render(7.15, scene, {...settings,trails:.65,brightness:0,inspectGroup:1});
    const afterGroupChange = mean(read());
    renderer.clearHistory();
    scene.exposure = 1;
    renderer.render(7.15,scene,{...settings,trails:.65,pulsing:1});
    const pulseBright = mean(read());
    scene.exposure = .28;
    renderer.render(7.15,scene,{...settings,trails:.65,pulsing:1});
    const pulseDimWithHistory = mean(read());
    return {time, motionDifference: difference(before,after), originalMean: mean(reference),
      audioModeMean: mean(before), camera, cameraDifference, retained, released, afterSourceChange, afterGroupChange,
      pulseBright, pulseDimWithHistory, glError: gl.getError()};
  });
  fs.mkdirSync(directory,{recursive:true});
  fs.writeFileSync(path.join(directory,'motion-regression.json'),JSON.stringify(result,null,2)+'\n');
  console.log(JSON.stringify(result,null,2));
  assert.ok(Math.abs(result.time-7.15)<.0001,'The renderer must use the supplied visual clock rather than freeze it at a constant');
  assert.ok(result.motionDifference>.01,'Advancing the audio-driven visual clock must preserve the original field movement');
  assert.ok(result.audioModeMean>result.originalMean*.45,'Audio mode must preserve the visible original field');
  assert.ok(result.cameraDifference>.001 && result.camera.some(v=>Math.abs(v)>.0001),'Camera sway must move the scene');
  assert.ok(result.retained>.02,'Trails must preserve actual previous-frame light positions');
  assert.ok(result.released<result.retained*.05,'Trails must decay after the current light disappears');
  assert.equal(result.afterSourceChange,0,'Changing the audio stream must clear old trails');
  assert.equal(result.afterGroupChange,0,'Inspecting a group must clear trails from the other groups');
  assert.ok(result.pulseDimWithHistory<result.pulseBright*.4,'Trail history must dim with the rhythmic exposure rather than keep the scene bright');
  assert.equal(result.glError,0);
  await page.locator('#camera').evaluate(element => {element.value='0';element.dispatchEvent(new Event('input'));});
  await page.waitForFunction(() => {
    const gl=document.querySelector('#visual').getContext('webgl2'), program=gl.getParameter(gl.CURRENT_PROGRAM);
    return Array.from(gl.getUniform(program,gl.getUniformLocation(program,'uCamera'))).every(value=>value===0);
  });
  await page.locator('#trails').evaluate(element => {element.value='0';element.dispatchEvent(new Event('input'));});
  await page.waitForFunction(() => {
    const gl=document.querySelector('#visual').getContext('webgl2'), program=gl.getParameter(gl.CURRENT_PROGRAM);
    return gl.getUniform(program,gl.getUniformLocation(program,'uHistoryWeight'))===0;
  });
  await page.locator('#trails').evaluate(element => {element.value='.8';element.dispatchEvent(new Event('input'));});
  await page.waitForFunction(() => {
    const gl=document.querySelector('#visual').getContext('webgl2'), program=gl.getParameter(gl.CURRENT_PROGRAM);
    return gl.getUniform(program,gl.getUniformLocation(program,'uHistoryWeight'))>.5;
  });
  assert.equal(await page.locator('#camera-value').textContent(),'0%');
  assert.equal(await page.locator('#trails-value').textContent(),'80%');
  const pageMean = () => page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>{
    const canvas=document.querySelector('#visual'),gl=canvas.getContext('webgl2');
    const pixels=new Uint8Array(canvas.width*canvas.height*4);
    gl.readPixels(0,0,canvas.width,canvas.height,gl.RGBA,gl.UNSIGNED_BYTE,pixels);
    let sum=0;for(let i=0;i<pixels.length;i+=4)sum+=(.2126*pixels[i]+.7152*pixels[i+1]+.0722*pixels[i+2])/255;
    resolve(sum/(pixels.length/4));
  })));
  await page.locator('#pulsing').evaluate(element=>{element.value='0';element.dispatchEvent(new Event('input'));});
  const steadyPage = await pageMean();
  await page.locator('#pulsing').evaluate(element=>{element.value='1';element.dispatchEvent(new Event('input'));});
  const dimPage = await pageMean();
  assert.ok(dimPage<steadyPage*.4,'The brightness rhythm slider must control the actual page, including retained trails');
  assert.equal(await page.locator('#pulsing-value').textContent(),'100%');
  console.log('Original motion, camera sway and temporal trail checks passed');
} finally {
  await browser.close();
  await new Promise(resolve=>server.close(resolve));
}
