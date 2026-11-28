import assert from 'node:assert/strict';

function installMeter(){
  const surface=document.querySelector('#scene'),w=surface.width,h=surface.height;
  function layer(width=w,height=h){
    const c=document.createElement('canvas');c.width=width;c.height=height;
    return c.getContext('2d',{willReadFrequently:true});
  }
  const frame=layer();
  function readFrame(){frame.drawImage(surface,0,0);return frame.getImageData(0,0,w,h).data;}
  let blank;
  window.rememberBlank=()=>{blank=readFrame();};
  window.checkTrace=words=>{
    const {media,photoFrame:f}=museRain.snapshot(),r=media.rects?.mist;
    const glyph=new Uint8Array(w*h),allowed=new Uint8Array(w*h);
    for(const word of words){
      const mw=Math.round(r[2]*1672),mh=Math.ceil(r[3]*941);
      const tile=layer(mw*2,mh*2);tile.scale(2,2);
      rainLettering.dewMask(tile,mw,mh,word);
      const screen=layer();
      screen.drawImage(tile.canvas,(r[0]-f[0])*w/f[2],(r[1]-f[1])*h/f[3],r[2]*w/f[2],r[3]*h/f[3]);
      const red=screen.getImageData(0,0,w,h).data;
      // Only glyph coverage (red) defines the permitted footprint; no haze or lighting channel.
      for(let j=0;j<glyph.length;j++)glyph[j]=Math.max(glyph[j],red[j*4]);
    }
    for(let y=2;y<h-2;y++)for(let x=2;x<w-2;x++){
      const i=y*w+x;if(glyph[i]<4)continue;
      for(let dy=-2;dy<=2;dy++)allowed.fill(1,i+dy*w-2,i+dy*w+3);
    }
    const current=readFrame(),ink=[];
    let offGlyph=0,maxOutside=0,changed=0;
    for(let i=0;i<glyph.length;i++){
      const j=i*4;
      const d=Math.max(Math.abs(current[j]-blank[j]),Math.abs(current[j+1]-blank[j+1]),Math.abs(current[j+2]-blank[j+2]));
      if(d>2)changed++;
      if(!allowed[i]){if(d>2)offGlyph++;maxOutside=Math.max(maxOutside,d);}
      if(glyph[i]>105)ink.push(d);
    }
    ink.sort((a,b)=>a-b);
    return {changed,offGlyph,maxOutside,glyphPixels:ink.length,medianInkDelta:ink[Math.floor(ink.length*.5)]||0};
  };
}

export async function checkDew({js,open,pkg,original}){
  const short='一盏街灯',long='雨落在旧唱片的纸套上，街口的灯亮了一盏又一盏；等伞下的人走过，玻璃里只剩回声。';
  const probes={};
  for(const [label,dir,flat] of [['before',original,false],['webgl',pkg,false],['canvas',pkg,true]]){
    if(!dir)continue;
    await open(dir,{fixture:1,...(flat?{flat:1}:{})});
    if(!await js('!!window.rainLettering'))continue;
    await js('('+installMeter.toString()+')()');
    const settings=value=>js('deliver({type:"settings",values:'+JSON.stringify(value)+'});step(2)');
    const cue=word=>js('deliver('+JSON.stringify({type:'media',title:'玻璃试片',lyrics:'[00:00.00]'+word})+');step()');
    const measure=words=>js('checkTrace('+JSON.stringify(words)+')');
    await settings({showNowPlaying:false,showLyrics:false,showSpectrum:false,rainAmount:0,grain:0,sceneMotion:false,frost:1});
    await cue(short);await js('deliver({type:"mediaPosition",position:1,playing:false});step(4);rememberBlank()');
    await settings({showLyrics:true});await js('step(25)');
    const result=probes[label]={short:await measure([short])};
    await cue(long);await js('step(6)');result.transition=await measure([short,long]);
    await js('step(21)');result.wrapped=await measure([long]);
    for(const [name,frost] of [['defaultFrost',.64],['dry',0]]){
      await settings({showLyrics:false,frost});await js('rememberBlank()');
      await settings({showLyrics:true});await js('step(25)');result[name]=await measure([long]);
    }
    await cue('');await js('step(25)');result.blank=await measure([]);
    assert.equal(result.blank.changed,0,'An empty cue must return to the unchanged pane');
    if(label==='before')continue;
    for(const v of Object.values(result)){
      assert.equal(v.offGlyph,0,label+' changed the glass away from the written strokes');
      assert(v.maxOutside<=1,label+' left a visible backplate');
    }
    for(const k of ['short','wrapped','defaultFrost','dry']){
      assert(result[k].glyphPixels>100&&result[k].medianInkDelta>12,label+' lost readable strokes at '+k);
    }
    assert(result.wrapped.medianInkDelta>result.dry.medianInkDelta,label+' stopped responding to the glass moisture');
  }
  return probes;
}
