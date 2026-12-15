(() => {
  'use strict';
  const song='ShopPress,"Noto Serif SC","Source Han Serif SC",SimSun,serif';
  const display='"Fraunces Press",Georgia,'+song;
  const imprint='"Segoe UI","Microsoft YaHei UI",Arial,sans-serif';
  const eastAsian=/[\u2e80-\u9fff\uac00-\ud7af\uf900-\ufaff]/u;
  const segmenter=typeof Intl.Segmenter==='function'?new Intl.Segmenter(undefined,{granularity:'grapheme'}):null;
  const chars=s=>segmenter?Array.from(segmenter.segment(s),v=>v.segment):Array.from(s);
  const clamp=(x,lo,hi)=>Math.max(lo,Math.min(hi,x));
  const inkGuard=8;
  let faceState=0,facePromise=null;
  function loadFace(){
    if(faceState||!document.fonts)return;
    faceState=1;
    const fonts=['italic 600 80px "Fraunces Press"','600 80px "Fraunces Press"','40px ShopPress'];
    facePromise=Promise.allSettled(fonts.map(font=>document.fonts.load(font)))
      .then(results=>{faceState=results.every(r=>r.status==='fulfilled'&&r.value.length)?2:3;});
  }
  function setType(ctx,font,spacing,word=0){
    ctx.font=font;
    if('fontKerning' in ctx)ctx.fontKerning='normal';
    if('letterSpacing' in ctx)ctx.letterSpacing=spacing+'px';
    if('wordSpacing' in ctx)ctx.wordSpacing=word+'px';
  }
  // Measure the ink rather than the advance. Italic overhangs are often
  // larger than the outer bearings, especially after a closing apostrophe.
  function ink(ctx,s){
    const m=ctx.measureText(s);
    return {text:s,left:m.actualBoundingBoxLeft,width:m.actualBoundingBoxLeft+m.actualBoundingBoxRight,
      up:m.actualBoundingBoxAscent,down:m.actualBoundingBoxDescent};
  }
  function shorten(ctx,text,room){
    if(ink(ctx,text).width<=room)return text;
    const pieces=chars(text);
    let lo=0,hi=pieces.length;
    while(lo<hi){
      const m=(lo+hi+1)>>>1;
      if(ink(ctx,pieces.slice(0,m).join('')+'…').width<=room)lo=m;else hi=m-1;
    }
    return pieces.slice(0,lo).join('').trimEnd()+'…';
  }
  function edition(title){
    const m=title.match(/^(.{1,320}?)\s*[(（]([^()（）]{1,60})[)）]$/u);
    return m&&/(?:\b(?:live|edit|mix|remix|acoustic|version|feat\.?|remaster(?:ed)?|instrumental|dj)\b|dj|混音|版|现场|伴奏|重制)/iu.test(m[2])?m[1].trim():title;
  }
  function songTitle(meta){
    return edition(meta.title)||meta.artist||meta.album;
  }
  // The small imprint sits on the downstage edge of the lyric. Never repeat
  // the title when it is already occupying the display line.
  function plaque(ctx,w,h,meta,asTitle){
    const name=songTitle(meta);
    const artist=meta.artist===name?'':meta.artist;
    const title=asTitle?'':name;
    const size=Math.min(h*.54,w*.046);
    const gap=artist&&title?size*1.5:0;
    const room=w-inkGuard*2-gap;
    const label=()=>setType(ctx,(eastAsian.test(title)?'400 ':'600 ')+size+'px '+imprint,size*.155);
    const byline=()=>setType(ctx,'400 '+(size*1.16)+'px '+display,size*.045);
    byline();
    const artistRun=ink(ctx,shorten(ctx,artist,room*(title?.43:1)));
    label();
    const songRun=ink(ctx,shorten(ctx,title,room-artistRun.width));
    const end=w-inkGuard;
    const base=h*.705;
    ctx.fillStyle='#daa96b';
    ctx.fillText(songRun.text,end-artistRun.width-gap-songRun.width+songRun.left,base);
    byline();
    ctx.fillStyle='#cebb9e';
    ctx.fillText(artistRun.text,end-artistRun.width+artistRun.left,base);
    return {title:name,lines:songRun.text?[songRun.text]:[],titleSize:size,credit:artistRun.text};
  }

  // Rank real phrasing ahead of equal line lengths. Skip splits inside a
  // contraction, between a base and a combining mark, or before punctuation.
  function couplet(ctx,text){
    const pieces=chars(text),full=ctx.measureText(text).width;
    let best=null,score=Infinity;
    for(let i=1;i<pieces.length;i++){
      const a=pieces.slice(0,i).join('').trimEnd(),b=pieces.slice(i).join('').trimStart();
      if(!a||!b||/^[,.;:!?，。；、！？：〗】）》’”」…]/u.test(b)||/[（【《「‘“]$/u.test(a))continue;
      const separated=/\s/u.test(pieces[i-1]+pieces[i]);
      if(!separated&&/[\p{L}\d'’\-]$/u.test(a)&&/^[\p{L}\d'’\-]/u.test(b)&&
        !eastAsian.test(pieces[i-1]+pieces[i]))continue;
      const proportion=ctx.measureText(a).width/Math.max(1,full);
      const phrase=/[，。；、！？,;:.!?—]$/u.test(a);
      const orphan=/(?:^| )(?:a|an|the|your|my|and|of|to|in|on|at|for|with|from)$/iu.test(a);
      const cost=Math.abs(proportion-.49)+(phrase?0:separated?.11:.15)+(orphan?.15:0);
      if(cost<score){best=[a,b];score=cost;}
    }
    return best;
  }
  function compose(ctx,w,h,text,asTitle,withImprint){
    const cjk=eastAsian.test(text);
    const face=cjk?'ShopPress':asTitle?'Fraunces Press':'Fraunces Press Italic';
    const family=cjk?'400 ':asTitle?'600 ':'italic 600 ';
    const set=size=>setType(ctx,family+size+'px '+(cjk?song:display),
      size*(cjk?.055:asTitle?.014:-.008),size*(cjk?0:.088));
    const room=(w-2*inkGuard)*.94;
    const boxH=h*(withImprint?.78:.96);
    const maxHeight=boxH*.81;
    const maxSize=Math.min(w*(cjk?.135:.17),boxH*(cjk?.72:.86));
    const minSize=Math.max(11,Math.min(w*.042,boxH*.22));
    const one=text.length>160?chars(text).slice(0,145).join('')+'…':text;
    set(60);
    const single=ink(ctx,one);
    const singleSize=Math.min(maxSize,60*room/Math.max(1,single.width));
    const pair=singleSize<maxSize*.56?couplet(ctx,one):null;
    const stagger=pair?room*.12:0;
    let lines=pair||[one];
    const cap=pair?maxHeight/(cjk?2.04:1.93):maxSize;
    const span=room-stagger;
    const widthAt60=Math.max(...lines.map(s=>ink(ctx,s).width));
    let size=Math.max(minSize,Math.min(cap,60*span/Math.max(1,widthAt60)));
    let runs,leading,block;
    for(let pass=0;pass<4;pass++){
      set(size);
      runs=lines.map(s=>ink(ctx,s));
      leading=pair?Math.max(size*(cjk?1.12:1.01),runs[0].down+runs[1].up+size*.09):0;
      block=runs[0].up+runs.at(-1).down+leading;
      const factor=Math.min(1,span/Math.max(1,...runs.map(r=>r.width)),maxHeight/Math.max(1,block));
      if(factor>=.999||size<=minSize)break;
      size=Math.max(minSize,size*factor*.994);
    }
    // A malformed or exceptionally long cue should not paint off the pane.
    if(runs.some(r=>r.width>span+1)){
      lines=lines.map(s=>shorten(ctx,s,span));
      runs=lines.map(s=>ink(ctx,s));
    }
    const top=(boxH-block)*.57;
    const positions=runs.map((r,i)=>({
      text:r.text,x:inkGuard+(i?stagger:0)+r.left,y:top+runs[0].up+i*leading
    }));
    return {positions,lyricSize:size,lines,face};
  }
  function dewMask(ctx,w,h,words,asTitle,withImprint){
    const run=compose(ctx,w,h,words,asTitle,withImprint);
    ctx.fillStyle='#000';ctx.fillRect(0,0,w,h);
    ctx.globalCompositeOperation='lighter';
    // R: sharp impression. G: shallow wet edge. B: diffusion during refocus.
    for(const {text,x,y} of run.positions){
      ctx.fillStyle='#f00';ctx.fillText(text,x,y);
      ctx.fillStyle='#0f0';ctx.fillText(text,x+.26,y+.83);
      ctx.save();
      ctx.filter='blur('+Math.max(2,run.lyricSize*.104)+'px)';
      ctx.fillStyle='#00f';ctx.fillText(text,x,y);
      ctx.restore();
    }
    return run;
  }
  function flatFog(slot,frost){
    if(!slot)return null;
    const q=Math.round(clamp(frost,0,1)*100);
    if(slot.flatRev===slot.rev&&slot.flatFrost===q)return slot.flat;
    const c=slot.canvas,w=c.width,h=c.height;
    const out=slot.flat??=document.createElement('canvas');out.width=w;out.height=h;
    const ctx=out.getContext('2d'),im=c.getContext('2d').getImageData(0,0,w,h),p=im.data,f=q/100;
    for(let i=0;i<p.length;i+=4){
      const ink=p[i]/255,lip=Math.max(0,(p[i]-p[i+1])/255),bloom=p[i+2]/255;
      p[i]=232+16*lip;p[i+1]=220+10*lip;p[i+2]=200;
      p[i+3]=Math.round(255*Math.min(1,ink*.97+bloom*(.05+.05*f)));
    }
    ctx.putImageData(im,0,0);slot.flatRev=slot.rev;slot.flatFrost=q;return out;
  }
  window.rainLettering=Object.freeze({inkGuard,songTitle,plaque,dewMask,flatFog,loadFace,fontRevision:()=>faceState,whenReady:()=>facePromise||Promise.resolve()});
})();
