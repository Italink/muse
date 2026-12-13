(() => {
  'use strict';
  const press='ShopPress,"Noto Serif SC","Songti SC",FangSong,serif';
  const roman='"Palatino Linotype","Book Antiqua",Georgia,serif';
  const brush='KaiTi,"Kaiti SC","STKaiti",FangSong,"Noto Serif SC",serif';
  const credit='"Noto Serif SC",FangSong,"Palatino Linotype",serif';
  const eastAsian=/[\u2e80-\u9fff\uac00-\ud7af\uf900-\ufaff]/u;
  const segmenter=typeof Intl.Segmenter==='function'?new Intl.Segmenter(undefined,{granularity:'grapheme'}):null;
  const chars=s=>segmenter?Array.from(segmenter.segment(s),v=>v.segment):Array.from(s);
  const clamp=(x,lo,hi)=>Math.max(lo,Math.min(hi,x));
  const track=(ctx,v)=>{if('letterSpacing' in ctx)ctx.letterSpacing=v+'px';};
  const inkGuard=4;
  const secondaryInset=18;
  // Canvas measures from the pen origin, not the first painted pixel.
  const penX=(ctx,s)=>inkGuard+(ctx.measureText(s).actualBoundingBoxLeft||0);
  let faceState=0,facePromise=null;
  function loadFace(){
    if(faceState||!document.fonts)return;
    faceState=1;
    facePromise=document.fonts.load('40px ShopPress').then(f=>{faceState=f.length?2:3;},()=>{faceState=3;});
  }
  function fit(ctx,s,w,ellipsis=true){
    if(ctx.measureText(s).width<=w)return s;
    const pieces=chars(s),suffix=ellipsis?'…':'';
    let lo=0,hi=pieces.length;
    while(lo<hi){const m=(lo+hi+1)>>>1;if(ctx.measureText(pieces.slice(0,m).join('')+suffix).width<=w)lo=m;else hi=m-1;}
    return pieces.slice(0,lo).join('').trimEnd()+suffix;
  }
  function edition(title){
    const m=title.match(/^(.{1,320}?)\s*[(（]([^()（）]{1,60})[)）]$/u);
    if(!m||!/(?:\b(?:live|edit|mix|remix|acoustic|version|feat\.?|remaster(?:ed)?|instrumental|dj)\b|dj|混音|版|现场|伴奏|重制)/iu.test(m[2]))return [title,''];
    return [m[1].trim(),m[2].trim()];
  }
  function plaque(ctx,w,meta){
    const [name,ed]=edition(meta.title||meta.album||meta.artist),latin=!eastAsian.test(name);
    const available=w-12;let size=44;
    const face=()=>{ctx.font=(latin?'italic 500 ':'400 ')+size+'px '+(latin?roman:press);track(ctx,latin?.25:size*.055);};
    face();while(size>34&&ctx.measureText(name).width>available){size--;face();}
    const title=fit(ctx,name,available),width=ctx.measureText(title).width,x=penX(ctx,title),y=43;
    const light=ctx.createLinearGradient(x,9,x+Math.max(60,width),y+4);
    light.addColorStop(0,'#d2c3a6');light.addColorStop(.28,'#e0d0b1');light.addColorStop(.64,'#caba9c');light.addColorStop(1,'#c0ad8e');
    ctx.fillStyle='rgba(31,24,18,.56)';ctx.fillText(title,x+.38,y+.7);ctx.fillStyle=light;ctx.fillText(title,x,y);
    const notes=[meta.artist,meta.album,ed].filter((s,i,a)=>s&&s!==name&&s!==meta.title&&a.indexOf(s)===i);
    if(notes.length){
      ctx.font='400 14.5px '+credit;track(ctx,.65);ctx.fillStyle='#b6a993';
      const line=fit(ctx,notes.join('  ·  '),Math.max(1,available-secondaryInset));
      ctx.fillText(line,secondaryInset+penX(ctx,line),65);
    }
    return {title:name,lines:[title],titleSize:size,credit:notes.join(' · '),typeface:latin?'Palatino italic':faceState===2?'ShopPress':'serif fallback'};
  }
  function wrap(ctx,text,w){
    if(ctx.measureText(text).width<=w)return [text];
    let head=fit(ctx,text,w,false);
    if(!eastAsian.test(text)){const k=head.lastIndexOf(' ');if(k>head.length*.58)head=head.slice(0,k);}
    return [head.trim(),fit(ctx,text.slice(head.length).trim(),w)].filter(Boolean);
  }
  function dewMask(ctx,w,h,words){
    const latin=!eastAsian.test(words),size=22;
    ctx.font=(latin?'italic 400 ':'400 ')+size+'px '+(latin?roman:brush);track(ctx,latin?.28:.62);
    const lines=wrap(ctx,words,Math.max(1,w-31-secondaryInset));
    ctx.fillStyle='#000';ctx.fillRect(0,0,w,h);
    ctx.lineWidth=latin?.35:.63;ctx.lineJoin='round';ctx.globalCompositeOperation='lighter';
    for(let i=0;i<lines.length;i++){
      ctx.save();ctx.translate(secondaryInset+penX(ctx,lines[i]),26+i*29);ctx.transform(1,-.009,.018,1,0,0);
      const trace=(color,x,y)=>{ctx.strokeStyle=ctx.fillStyle=color;ctx.strokeText(lines[i],x,y);ctx.fillText(lines[i],x,y);};
      // Coverage and two sub-pixel profiles for the meniscus normal. The dry pane stays black.
      trace('#f00',0,0);trace('#0f0',.20,.50);trace('#00f',-.17,-.38);
      ctx.restore();
    }
    return {lyricSize:size,lines};
  }
  function flatFog(slot,frost){
    if(!slot)return null;
    const q=Math.round(clamp(frost,0,1)*100);
    if(slot.flatRev===slot.rev&&slot.flatFrost===q)return slot.flat;
    const c=slot.canvas,w=c.width,h=c.height;
    const out=slot.flat??=document.createElement('canvas');out.width=w;out.height=h;
    const ctx=out.getContext('2d'),im=c.getContext('2d').getImageData(0,0,w,h),p=im.data,f=q/100;
    for(let i=0;i<p.length;i+=4){
      const cut=p[i]/255,slope=(p[i+1]-p[i+2])/255,lip=Math.max(0,slope);
      const x=(i/4%w)/w,toLamp=.5+.5*Math.cos((x-.22)*4.6);
      const weight=(cut*(.23+.13*f)+lip*(.24+.22*f))*(.86+.14*toLamp);
      p[i]=139+15*toLamp;p[i+1]=140+3*toLamp;p[i+2]=137-8*toLamp;p[i+3]=Math.round(Math.min(1,weight)*255);
    }
    ctx.putImageData(im,0,0);slot.flatRev=slot.rev;slot.flatFrost=q;return out;
  }
  window.rainLettering=Object.freeze({inkGuard,plaque,dewMask,flatFog,loadFace,fontRevision:()=>faceState,whenReady:()=>facePromise||Promise.resolve()});
})();
