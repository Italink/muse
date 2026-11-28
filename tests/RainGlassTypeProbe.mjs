import assert from 'node:assert/strict';
import fs from 'node:fs';

function measureInk(meta,words){
  const w=300,h=80,scale=4;
  function ctx(){
    const c=document.createElement('canvas');c.width=w*scale;c.height=h*scale;
    const g=c.getContext('2d',{willReadFrequently:true});g.scale(scale,scale);return g;
  }
  function left(g,top,bottom,base){
    const c=g.canvas,p=g.getImageData(0,0,c.width,c.height).data;
    const b=base?.getImageData(0,0,c.width,c.height).data;
    for(let x=0;x<c.width;x++)for(let y=top*scale;y<bottom*scale;y++){
      const k=(y*c.width+x)*4;
      if(p[k]>80&&p[k+3]>64&&(!b||Math.abs(p[k+3]-b[k+3])>64||Math.abs(p[k]-b[k])>16))return x/scale;
    }
    throw Error('No ink in the measured strip');
  }
  const title=ctx(),full=ctx(),f=ctx();
  rainLettering.plaque(title,w,{...meta,artist:'',album:''});rainLettering.plaque(full,w,meta);
  const v=rainLettering.dewMask(f,w,h,words),xs=[left(title,0,h),left(full,0,h,title),left(f,0,31)];
  if(v.lines.length===2)xs.push(left(f,32,71));
  const offsets=xs.slice(1).map(x=>x-xs[0]);
  return {xs,lines:v.lines.length,offsets,subordinateSpread:Math.max(...offsets)-Math.min(...offsets)};
}

export async function checkType({js,open,monitor,wait,shot,pkg,original,sample,metadata,horizontal}){
  let cover;
  if(sample){
    const b=fs.readFileSync(sample);
    cover='data:image/'+(b[0]===0xff?'jpeg':'png')+';base64,'+b.toString('base64');
  }
  const song=metadata?JSON.parse(fs.readFileSync(metadata,'utf8')):{title:'听雨',artist:'夜航',album:'听雨',line:{text:'听雨的人，经过橱窗'}};
  const sung=song.line.text,tag=song.credit?.text||'作词：周仁';
  const songEvent={type:'media',title:song.title,artist:song.artist,album:song.album,lyrics:'[00:00.00]'+tag+'\n[00:04.00]'+sung+'\n[00:09.00]编曲：署名\n[00:12.00]如果你问：雨会停吗'};
  const steps=()=>js('step(23)'),state=()=>js('museRain.snapshot().media');
  const event=(o)=>js('deliver('+JSON.stringify(o)+');step()'),pos=t=>event({type:'mediaPosition',position:t,rate:1,playing:false});
  const change=async(obj,drop=false)=>{
    await js('deliver({...'+JSON.stringify({...songEvent,...obj})+',cover:'+(drop?"''":'qaCover')+'});step()');
    await pos(5);if(!drop)await wait(()=>js('step();museRain.snapshot().media.cover'));await steps();
  };
  const results={cover:cover?'local cover fixture':'test chip',lyric:metadata?'one player cue':'synthetic fixture',matrix:[],ink:{}};
  const checkSafe=async()=>{
    const {media:s,photoFrame:f}=await js('museRain.snapshot()'),{copy:a,mist:b,sleeve:j}=s.rects;
    for(const r of [a,b,j]){
      assert(r[0]>=f[0]-.0001&&r[0]+r[2]<=f[0]+f[2]+.0001&&r[1]>=f[1]-.0001&&r[1]+r[3]<=f[1]+f[3]+.0001,'Outside camera crop: '+r);
    }
    assert(a[0]+a[2]<=b[0]||b[0]+b[2]<=a[0]||a[1]+a[3]<=b[1]||b[1]+b[3]<=a[1],'Caption collides with sung verse');
    assert.equal(s.writing,'horizontal');assert.equal(s.titleLines.length,1);
    assert.equal(a[0],b[0]);assert(b[1]>=a[1]+a[3]-.0001&&Math.abs(a[1]-Math.max(.192,f[1]+.022*f[3]))<.0001);
    assert.equal(s.lyricSize,22);assert(s.titleSize>=34&&s.titleSize<=44);
    const inset=(a[0]-Math.max(820/1672,f[0]))*1672+4;
    assert(Math.abs(inset-Math.min(20,f[2]*1672*.05))<.1);
    return s;
  };
  for(const [key,dir] of [['before',original],['horizontal-reference',horizontal],['after',pkg]]){
    if(!dir)continue;
    await monitor(1920,1080);await open(dir,{fixture:1});
    await js('window.qaCover='+(cover?JSON.stringify(cover):"(()=>{const c=document.createElement('canvas');c.width=c.height=90;const x=c.getContext('2d');x.fillStyle='#b1aba0';x.fillRect(0,0,90,90);return c.toDataURL();})()"));
    await event({type:'settings',values:{showNowPlaying:true,showLyrics:true,renderScale:1,rainAmount:.58,rainSpeed:.55,frost:.64,spectrumPosition:'front',musicReactive:false}});
    await change({});await pos(1);await steps();
    await wait(()=>js("step();['ShopPress','Palatino italic'].includes(museRain.snapshot().media.face)"));await shot(key+'-song-intro');
    const intro=await state();
    if(key==='after'){
      assert(!intro.fog&&!intro.line&&intro.plaque&&intro.cover);
      assert(intro.byline.includes(song.artist));await checkSafe();
    }
    await pos(5);await steps();await shot(key+'-song-verse');const verse=await state();
    assert.equal(verse.line,sung);assert.deepEqual(verse.rects.copy,intro.rects.copy);assert.equal(verse.letterings,intro.letterings);
    await change({artist:'',album:'',lyrics:''});
    const titleOnly=await shot(key+'-title-only');
    if(key==='before')results.baselineTitleFrame=titleOnly;
    if(key==='after'&&results.baselineTitleFrame)assert.equal(titleOnly,results.baselineTitleFrame,'Title-only frame changed');
    await change({});
    results.ink[key]=[];
    for(const [title,artist,phrase] of [
      [song.title,song.artist,'在玻璃前听雨的人走到了街口，雨还在慢慢落下'],
      ['听雨','林川','回声从屋檐一直落到远处的站牌，路过的人轻声告别'],
      ['Afternoon','Iris Vale','Shadows move slowly across the evening window while the little shop is closing'],
      ['J之夜','Mae 林','沿街的 wind rattles the shutters, while a night tram goes by']
    ]){
      const m=await js('('+measureInk.toString()+')('+JSON.stringify({title,artist,album:''})+','+JSON.stringify(phrase)+')');
      assert.equal(m.lines,2);
      results.ink[key].push({title,...m});
      if(key==='after'){
        assert(m.offsets.every(x=>Math.abs(x-18)<=1.5),'Missing subordinate indent: '+JSON.stringify(m));
        assert(m.subordinateSpread<=1.5,'Wrapped verse and byline must share one inset');
      }
    }
    if(key!=='after'){results.reference=verse.rects;continue;}
    if(results.reference){assert.equal(verse.rects.copy[1],results.reference.copy[1]);assert.equal(verse.rects.mist[1],results.reference.mist[1]);assert.deepEqual(verse.rects.sleeve,results.reference.sleeve);}
    await checkSafe();await pos(10);await steps();assert.equal((await state()).fog,false);
    const parsed=await js("rainShopMedia.parseLrc('[00:00.00]作 词 ：周仁\\n[00:00.00]如果你问：雨会停吗\\n[00:02.00]编曲：夜航\\n[00:03.00]作曲的人在雨里走\\n[00:05.00]Lyrics by: A. B.\\n[00:06.00]好好说：再见\\n[00:06.00]词/曲：署名')");
    assert.deepEqual(parsed.map(c=>c.text),['如果你问：雨会停吗','','作曲的人在雨里走','','好好说：再见']);
    for(const [k,title,artist] of [
      ['latin','A House Beneath the Evening Rain','Iris Vale'],
      ['mixed','午夜慢车 Midnight Express (Live)','林远 · The Trio'],
      ['long','雨季最后一夜我们沿着河岸走回那间唱片店','冰洁'],
      ['short','雨','冰洁']
    ]){
      await change({title,artist,album:''});const s=await checkSafe();
      assert.deepEqual(s.rects,verse.rects,k+' moved the layout');
      results.matrix.push({k,writing:s.writing,lines:s.titleLines,byline:s.byline,titleSize:s.titleSize});
      if(k!=='short')await shot('layout-'+k);
    }
    await change({title:'雾里听雨',album:''},true);await shot('layout-no-jacket');assert(!(await checkSafe()).cover);
    assert.deepEqual((await state()).rects,verse.rects,'Missing art moved the lettering');
    await change({});
    for(const [k,w,h] of [['narrow',620,980],['phone',390,844],['scope',2560,720]]){
      await monitor(w,h);await js("window.dispatchEvent(new Event('resize'));step(24)");await checkSafe();await shot('layout-'+k);
    }
    await monitor(1440,810);
  }
  return results;
}
