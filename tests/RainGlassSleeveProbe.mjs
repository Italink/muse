import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

function toolsInPage(){
  window.calibrationCover=()=>{
    const c=document.createElement('canvas');c.width=c.height=768;
    const g=c.getContext('2d');g.fillStyle='#eae8df';g.fillRect(0,0,768,768);
    g.fillStyle='#202020';g.fillRect(120,120,528,528);
    g.fillStyle='#eee';
    for(let i=0;i<12;i++)g.fillRect(144+i*40,192,20,90);
    g.save();g.beginPath();g.rect(160,350,448,180);g.clip();g.translate(384,440);g.rotate(.23);
    for(let x=-350;x<350;x+=16)g.fillRect(x,-200,8,400);g.restore();
    return c.toDataURL('image/png');
  };
  window.probeCrop=()=>{
    const c=document.querySelector('#scene'),s=museRain.snapshot(),w=c.width,h=c.height,f=s.photoFrame,r=s.media.rects.sleeve;
    const x=Math.floor((.814-f[0])/f[2]*w),y=Math.floor((.431-f[1])/f[3]*h);
    const crop=document.createElement('canvas');crop.width=Math.round(.166*w/f[2]);crop.height=Math.round(.260*h/f[3]);
    crop.getContext('2d').drawImage(c,x,y,crop.width,crop.height,0,0,crop.width,crop.height);
    const project=window.rainSleeve?.project||((u,v)=>[65+371*u-.066*371*(1-v),167-.037*371*u+.986*371*(1-v)]);
    const pixel=(u,v)=>{const [a,b]=project(u,v);return [(r[0]+a/480*r[2]-f[0])*w/f[2]-x,(r[1]+b/566*r[3]-f[1])*h/f[3]-y];};
    return {png:crop.toDataURL().split(',')[1],quad:[pixel(0,1),pixel(1,1),pixel(1,0),pixel(0,0)],bars:[pixel(144/768,1-232/768),pixel(624/768,1-232/768)],origin:[x,y],size:[w,h],renderer:s.renderer,uploads:s.media.uploads};
  };
}

export async function checkSleeve({js,open,monitor,wait,pkg,original,review,sample}){
  const report={};
  let source=null;
  if(sample){
    const b=fs.readFileSync(sample);
    source='data:image/'+(b[0]===0xff?'jpeg':'png')+';base64,'+b.toString('base64');
  }
  for(const [label,dir] of [['before',original],['after',pkg]]){
    if(!dir)continue;
    for(const [name,w,h,flat] of [['4k',3840,2160,false],['hd',1920,1080,false],['flat',1920,1080,true]]){
      await monitor(w,h);await open(dir,{fixture:1,...(flat?{flat:1}:{})});await js('('+toolsInPage.toString()+')()');
      const set=v=>js('deliver({type:"settings",values:'+JSON.stringify(v)+'});step(2)');
      const cover=async url=>{
        await js('deliver({type:"media",title:"",artist:"",album:"",lyrics:"",cover:'+url+'});step()');
        await wait(()=>js('step();museRain.snapshot().media.cover'));
        await js('step(17)');
      };
      const snap=async n=>{
        const k=[label,name,n].join('-'),obj=await js('probeCrop()');
        fs.writeFileSync(path.join(review,k+'.png'),Buffer.from(obj.png,'base64'));delete obj.png;
        assert.deepEqual(obj.size,[w,h]);assert.equal(obj.renderer,flat?'Canvas2D-fallback':'WebGL2');report[k]=obj;
        if(!flat)assert.equal(await js("document.querySelector('canvas').getContext('webgl2').getError()"),0);
      };
      await set({showNowPlaying:true,showLyrics:false,showSpectrum:false,sceneMotion:false,grain:0,depthStrength:.85,rainAmount:0,frost:0,refraction:.75});
      await cover('calibrationCover()');await snap('card');
      if(!flat&&name==='4k'&&label==='after'){
        await set({rainAmount:.95,frost:0,refraction:0});await snap('rain-straight');
        await set({refraction:1.5});await snap('rain-refracted');
        await set({frost:1});await snap('rain-card');
        await set({rainAmount:0,frost:0,refraction:.75});
      }
      if(source&&name==='4k'){
        await cover(JSON.stringify(source));await snap('actual-dry');
        await set({frost:1,rainAmount:.95,rainSpeed:1.4,grain:.3,refraction:.75});await snap('actual-rain');
      }
      const cnt=await js('museRain.snapshot().media.uploads');await js('step(5)');assert.equal(await js('museRain.snapshot().media.uploads'),cnt);
      if(name==='hd'){
        await js("deliver({type:'media',title:'铜色题签',artist:'Night Studio',lyrics:'[00:00.00]玻璃上的水痕',cover:''});deliver({type:'mediaPosition',position:2,playing:false});deliver({type:'settings',values:{showLyrics:true}});step(25)");
        await wait(()=>js("step();museRain.snapshot().media.face==='ShopPress'&&museRain.snapshot().media.fog"));
        const digest=await js("(async()=>{const c=document.querySelector('#scene'),g=c.getContext('webgl2'),p=new Uint8Array(c.width*c.height*4);g.readPixels(0,0,c.width,c.height,g.RGBA,g.UNSIGNED_BYTE,p);return Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',p))).map(x=>x.toString(16).padStart(2,'0')).join('');})()");
        report[label+'-no-cover']=digest;
      }
    }
  }
  if(report['before-no-cover']){
    assert.notEqual(report['after-no-cover'],report['before-no-cover'],'The new typography must work even with no album art');
    for(const size of ['4k','hd','flat']){
      const a='before-'+size+'-card',b='after-'+size+'-card';
      assert.deepEqual(report[a].quad,report[b].quad,'Album perspective changed');
      assert(fs.readFileSync(path.join(review,a+'.png')).equals(fs.readFileSync(path.join(review,b+'.png'))),'The rendered jacket changed at '+size);
    }
  }
  return report;
}
