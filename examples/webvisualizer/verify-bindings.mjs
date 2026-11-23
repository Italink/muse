import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';
import {createServer, repoRoot} from '../webbenchmark/server.mjs';
import {stemFixture} from './verify-stems.mjs';
const require = createRequire(import.meta.url), {chromium} = require(path.join(repoRoot, 'build/web-tools/node_modules/playwright'));
const directory = path.join(repoRoot, 'build/web-visualizer-check');
const server = await createServer(0), browser = await chromium.launch({headless: true,
  executablePath: process.env.SPECTRUM_BROWSER ?? 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'});
try {
  const page = await browser.newPage({viewport: {width: 480, height: 320}});
  const errors = []; page.on('pageerror', e => errors.push(e.message));
  await page.goto(`http://127.0.0.1:${server.address().port}/visualizer/`);
  const result = await page.evaluate(async fixtures => {
    const [{VisualResponse, decodeNativeFrame}, {ShaderRenderer}, shader] = await Promise.all([
      import('./audio-frame.mjs'), import('./renderer.mjs'), fetch('./zippy-zaps.frag').then(r => r.text()),
    ]);
    const canvas = document.createElement('canvas'), renderer = new ShaderRenderer(canvas, shader, () => {}), gl = canvas.getContext('webgl2');
    const settings = {reactive: true, response: 1, brightness: 1, quality: 1, camera: 0, trails: 0, pulsing: 0};
    const pixels = (scene, group = 0) => {
      renderer.render(7, scene, {...settings, inspectGroup: group});
      const bytes = new Uint8Array(canvas.width * canvas.height * 4);
      gl.readPixels(0, 0, canvas.width, canvas.height, gl.RGBA, gl.UNSIGNED_BYTE, bytes); return bytes;
    };
    const difference = (a,b) => a.reduce((sum, value, i) => sum + (i % 4 < 3 ? Math.abs(value - b[i]) : 0), 0) / (a.length / 4 * 3 * 255);
    const scenes = fixtures.map(raw => {const scene = new VisualResponse();scene.receive(decodeNativeFrame(raw,1),.1);scene.update(.016,.1);return scene;});
    const quiet = pixels(scenes[0]), vocalDifference = difference(quiet, pixels(scenes[1]));
    const geometry = [0,1,2].map(index => {
      const scene = scenes[index+2]; scene.electricTexture.fill(0); scene.electricTexture.fill(.7, index*64, (index+1)*64);
      const groups = [1,2,3].map(group => {
        scene.arcPhases.fill(0); const before = pixels(scene, group);
        scene.arcPhases[index] = .6; return difference(before,pixels(scene,group));
      });
      return {index, groups};
    });
    const rows = [0,1,2].map(index => {
      const scene = new VisualResponse(); const before = [1,2,3].map(group => pixels(scene, group));
      scene.electricTexture.fill(.8,index*64,(index+1)*64);
      return [1,2,3].map((group,i) => difference(before[i],pixels(scene,group)));
    });
    return {vocalDifference, geometry, rows, glError: gl.getError()};
  }, [stemFixture(), stemFixture({vocals:.4}), ...['drums','bass','other'].map(id => stemFixture({active:[id]}))]);
  assert.equal(result.vocalDifference,0,'Vocal spectrum must not illuminate the background');
  for (const {index,groups} of result.geometry) groups.forEach((value, i) => i===index ? assert.ok(value>.001) : assert.equal(value,0));
  result.rows.forEach((groups,index) => groups.forEach((value,i) => i===index ? assert.ok(value>.001) : assert.equal(value,0)));
  assert.equal(result.glError,0);
  await page.setViewportSize({width:1440,height:1000});
  if (await page.locator('#effects-panel').isVisible() == false) await page.locator('#settings-toggle').click();
  await page.locator('#arc-binding-0').selectOption('other'); await page.locator('#arc-binding-2').selectOption('off');
  await page.locator('#inspect-group').selectOption('1');
  assert.deepEqual(await page.evaluate(() => window.spectrumVisualizer.light.bindings),['other','bass','off']);
  assert.equal(await page.locator('#spectrum').getAttribute('aria-label'),'Vocals 人声实时频谱');
  assert.equal(await page.locator('#open-file, #share-audio, #example').count(),0,'Realtime view must not expose obsolete audio inputs');
  assert.deepEqual(errors,[]);
  fs.mkdirSync(directory,{recursive:true}); fs.writeFileSync(path.join(directory,'stem-bindings.json'),JSON.stringify(result,null,2)+'\n');
  console.log(JSON.stringify(result,null,2)); console.log('Stem texture isolation, arc geometry, vocal isolation and UI binding checks passed');
} finally {await browser.close(); await new Promise(resolve => server.close(resolve));}
