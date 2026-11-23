import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {createRequire} from 'node:module';
import {createServer,repoRoot} from '../webbenchmark/server.mjs';
import {stemFixture} from './verify-stems.mjs';
const require=createRequire(import.meta.url),{chromium}=require(path.join(repoRoot,'build/web-tools/node_modules/playwright'));
const server=await createServer(0),browser=await chromium.launch({headless:true,executablePath:process.env.SPECTRUM_BROWSER??'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe'});
try{
  const page=await browser.newPage({viewport:{width:480,height:320}});await page.goto(`http://127.0.0.1:${server.address().port}/visualizer/`);
  const result=await page.evaluate(async raw=>{
    const [{VisualResponse,decodeNativeFrame},{ShaderRenderer},shader]=await Promise.all([import('./audio-frame.mjs'),import('./renderer.mjs'),fetch('./zippy-zaps.frag').then(r=>r.text())]);
    const canvas=document.createElement('canvas'),renderer=new ShaderRenderer(canvas,shader,()=>{}),gl=canvas.getContext('webgl2');
    const scene=new VisualResponse(),settings={reactive:true,response:1,brightness:1,quality:1,camera:0,trails:.65,pulsing:1};
    const mean=()=>{renderer.render(7,scene,settings);const pixels=new Uint8Array(canvas.width*canvas.height*4);gl.readPixels(0,0,canvas.width,canvas.height,gl.RGBA,gl.UNSIGNED_BYTE,pixels);let sum=0;for(let n=0;n<pixels.length;n+=4)sum+=pixels[n]+pixels[n+1]+pixels[n+2];return sum/(pixels.length/4*3*255);};
    const baseline=structuredClone(raw);
    for(const track of Object.values(baseline.stems)){track.audioTime=.08;track.heights.fill(0);track.rmsDbfs=-120;track.counts={onset:0,accent:0,beat:0};}
    scene.receive(decodeNativeFrame(baseline,1),.08);scene.update(.016,.08);const quiet=mean();
    scene.receive(decodeNativeFrame(raw,1),.1);scene.update(.016,.1);
    for(let n=1;n<=8;++n)scene.update(1/60,.1+n/60);
    const peak=mean(),peakExposure=scene.exposure;
    for(let n=1;n<=120;++n)scene.update(1/60,.24+n/60);
    const after=mean();return{quiet,peak,after,peakExposure,finalExposure:scene.exposure,glError:gl.getError()};
  },stemFixture({active:['drums']}));
  assert.ok(result.peak>result.quiet*1.5,'BGM onset must visibly brighten the actual WebGL output');
  assert.ok(result.after<result.peak*.7,'Actual retained trails must dim after BGM stops');
  assert.ok(result.peakExposure>result.finalExposure*1.5);assert.equal(result.glError,0);
  fs.writeFileSync(path.join(repoRoot,'build/web-visualizer-check/stem-rhythm.json'),JSON.stringify(result,null,2)+'\n');
  console.log(JSON.stringify(result));console.log('BGM-triggered emission and rhythmic exposure with actual retained trails passed');
}finally{await browser.close();await new Promise(resolve=>server.close(resolve));}
