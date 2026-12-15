(() => {
  'use strict';
  const PHOTO_W=1672,PHOTO_H=941,book=window.rainSleeve;
  const {width:WIDTH,height:HEIGHT,scale}=book;
  const clean=(s,n=400)=>typeof s==='string'?s.replace(/[\u0000-\u001f]+/g,' ').replace(/\s+/g,' ').trim().slice(0,n):'';
  const sat=x=>Math.max(0,Math.min(1,x));
  const easing=t=>{t=sat(t);return t*t*(3-2*t);};

  const roles=new Set(('词 曲 作词 作曲 词曲 作词作曲 填词 编曲 编写 编配 演唱 原唱 和声 和音 配唱 混音 混录 录音 母带 母带处理 监制 音乐监制 制作 制作人 音乐制作人 录音师 混音师 母带工程师 出品 出品人 发行 统筹 吉他 贝斯 键盘 鼓 弦乐 歌词 改编 策划 宣发 推广 歌手 专辑 作詞 作曲 詞 曲 詞曲 編曲 製作人 監製 錄音 混音師 lyrics lyricsby lyricist wordsby music musicby composer composedby arranger arrangedby producer producedby mixedby mastering songwriter vocals guitar bass drums keyboards').split(' '));
  function isCredit(text){
    if(/^(?:此歌曲为没有填词的纯音乐|纯音乐)[，,、\s]*请(?:您)?欣赏[。.!！]?$/u.test(text))return true;
    const m=text.match(/^[（(【[]?\s*(.{1,35}?)\s*(?:[:：﹕︰]|\s[-–—]\s)\s*(\S.*)$/u);
    if(!m)return false;
    return m[1].toLowerCase().replace(/[\s\u200b\ufeff]/gu,'').split(/[/／&＆、+]+/u).every(s=>roles.has(s));
  }

  function parseLrc(source){
    if(typeof source!=='string'||!source)return [];
    const body=source.slice(0,160000),result=[];
    const offset=Number(body.match(/\[offset\s*:\s*([+-]?\d+)\]/i)?.[1]||0)/1000;
    for(const row of body.split(/\r?\n/)){
      const times=[...row.matchAll(/\[(\d{1,3}):([0-5]?\d)(?:[.:](\d{1,3}))?\]/g)];
      if(!times.length)continue;
      const last=times.at(-1);
      const value=clean(row.slice(last.index+last[0].length).replace(/<\d+:\d{1,2}(?:[.:]\d+)?>/g,''),650);
      const text=isCredit(value)?'':value;
      for(const [,m,s,f] of times)result.push({t:Number(m)*60+Number(s)+Number('0.'+(f||'0'))+offset,text});
    }
    result.sort((a,b)=>a.t-b.t);
    const out=[];
    for(const cue of result){
      if(out.length&&out.at(-1).t===cue.t){if(!out.at(-1).text)out[out.length-1]=cue;}
      else out.push(cue);
    }
    return out;
  }
  function cueIndex(cues,t){
    let lo=0,hi=cues.length;
    while(lo<hi){const mid=(lo+hi)>>>1;if(cues[mid].t<=t)lo=mid+1;else hi=mid;}
    return lo-1;
  }
  function lineAt(cues,t){
    return cues[cueIndex(cues,t)]?.text||'';
  }
  function layout(f){
    const portrait=f[2]<0.45;
    const right=f[0]+f[2],margin=portrait?f[2]*0.075:Math.min(.014,f[2]*.035);
    // The inner edge of the photographed jamb is at x=820 on the 1672px plate.
    const paneLeft=Math.max(820/PHOTO_W,f[0]+(portrait?margin:0)),inset=portrait?Math.min(12,f[2]*PHOTO_W*.03):Math.min(44,f[2]*PHOTO_W*.05);
    const left=paneLeft+(inset-window.rainLettering.inkGuard)/PHOTO_W,end=Math.min(.923,right-margin);
    const top=Math.max(portrait?.216:.204,f[1]+.032*f[3]);
    const hScale=Math.max(.56,Math.min(1,f[2]/.43,(.39-top)/.165));
    // Keep the lower boundary fixed: the reflections start at this edge.
    const width=Math.max(1/PHOTO_W,Math.min(.411,end-left));
    const mist=[left,top,width,.165*hScale];
    const copy=[left,top+.130*hScale,width,.035*hScale];
    const w=Math.min(.111,f[2]*.222),r=Math.min(.948,right-margin);
    const h=w*PHOTO_W/PHOTO_H*HEIGHT/WIDTH;
    return {copy,mist,sleeve:[r-w,book.sillY-h*book.footY/HEIGHT,w,h]};
  }
  function pair(readback=false,single=false){return {slots:Array.from({length:single?1:2},()=>({canvas:null,rev:0})),index:0,has:false,prev:null,start:0,readback};}
  function clearPair(p){p.has=false;p.prev=null;}
  function paint(p,w,h,fn,now,fade){
    const previous=p.has&&p.slots.length>1?p.slots[p.index]:null;p.index=(p.index+1)%p.slots.length;const s=p.slots[p.index];
    s.canvas??=document.createElement('canvas');
    if(s.canvas.width!==w||s.canvas.height!==h){s.canvas.width=w;s.canvas.height=h;}
    const ctx=s.canvas.getContext('2d',p.readback?{willReadFrequently:true}:undefined);ctx.clearRect(0,0,w,h);ctx.save();fn(ctx);ctx.restore();
    s.rev++;p.has=true;p.prev=previous;p.start=fade?now:now-1;
  }
  function create(){
    const copy=pair(),sleeve=pair(true,true),mist=pair(true),letter=window.rainLettering;
    let meta={title:'',artist:'',album:''},identity='',raw='',cues=[],clock=null,source='',stamp=0,art=null;
    let pendingCover=Promise.resolve(),resolveCover=null,lastNow=0;
    let key='',artDone=null,lastCopy='',lastLine='',rects=null,mistKey='',blanking=false,seek=false,mistSpan=.36;
    let metrics={},display={},posterRole='',lastStyle='';
    const counts={letterings:0,inscriptions:0,jackets:0,uploads:0};
    function settleCover(){
      if(!resolveCover)return;
      const done=resolveCover;resolveCover=null;done();
    }
    function cover(src){
      if(src===source)return;
      const token=++stamp;source=src;art=null;artDone=null;clearPair(sleeve);settleCover();
      if(!src){pendingCover=Promise.resolve();return;}
      const image=new Image();
      pendingCover=new Promise(resolve=>{resolveCover=resolve;});
      image.onload=()=>{if(stamp===token&&image.naturalWidth&&image.naturalHeight)art=image;if(stamp===token)settleCover();};
      image.onerror=()=>{if(stamp===token){art=null;settleCover();}};
      image.src=src;
    }
    function receive(data,now=null){
      if(data?.version!==1)return;
      if(data.type==='media'){
        const next={title:clean(data.title),artist:clean(data.artist),album:clean(data.album)};
        const id=JSON.stringify([next.title,next.artist,next.album]);
        if(id!==identity){meta=next;identity=id;clock=null;key=mistKey='';blanking=seek=false;clearPair(copy);clearPair(mist);clearPair(sleeve);artDone=null;cover('');}
        const body=typeof data.lyrics==='string'?data.lyrics.slice(0,160000):'';
        if(body!==raw){raw=body;cues=parseLrc(body);}
        const src=typeof data.cover==='string'&&data.cover.length<=1500000&&/^data:image\/(?:png|jpeg);base64,/i.test(data.cover)?data.cover:'';
        cover(src);
      }else if(data.type==='mediaPosition'){
        const refNow=Number.isFinite(now)?now:lastNow;
        if(clock&&clock.now!==null&&Number.isFinite(data.position)&&Math.abs(clock.t+Math.max(0,refNow-clock.now)*clock.rate-data.position)>1.1)seek=true;
        clock=Number.isFinite(data.position)?{t:data.position,now:Number.isFinite(now)?now:null,pendingStamp:!Number.isFinite(now),duration:data.duration>0?data.duration:Infinity,rate:data.playing?(Number.isFinite(data.rate)?data.rate:1):0}:null;
      }
    }
    function tick(now,f,settings){
      lastNow=now;
      if(clock&&clock.pendingStamp){clock.now=now;clock.pendingStamp=false;}
      const name=letter.songTitle(meta);
      const identified=settings.showNowPlaying&&name;
      const t=clock?Math.max(0,Math.min(clock.duration,clock.t+Math.max(0,now-(clock.now??now))*clock.rate)):null;
      const index=settings.showLyrics&&t!==null&&name?cueIndex(cues,t):-1;
      const words=index>=0?cues[index].text:'';
      const next=cues[index+1];
      // Do not flash a title during a short breath in an otherwise timed verse.
      const breath=!words&&index>=0&&next&&next.t-cues[index].t<1.4;
      const asTitle=!!identified&&!words&&!breath;
      const hero=asTitle?identified:words;
      const imprint=!!identified&&(!asTitle||!!meta.artist&&meta.artist!==identified);
      lastLine=words;
      posterRole=words?'verse':asTitle?'title':'';
      if(!identified&&!words&&!(settings.showNowPlaying&&art)){
        clearPair(copy);clearPair(sleeve);clearPair(mist);
        key=mistKey='';artDone=null;lastCopy='';blanking=seek=false;return;
      }
      rects=layout(f);
      if(identified||hero)letter.loadFace();
      const revision=letter.fontRevision();
      if(imprint){
        const w=Math.round(rects.copy[2]*PHOTO_W),h=Math.ceil(rects.copy[3]*PHOTO_H);
        const signature=[w,h,revision,asTitle,identity].join('|');
        if(key!==signature||!copy.has){
          clearPair(copy);
          paint(copy,w*2,h*2,ctx=>{
            ctx.scale(2,2);metrics=letter.plaque(ctx,w,h,meta,asTitle);
          },now,false);
          key=signature;counts.letterings++;
        }
      }else{key='';clearPair(copy);}
      lastCopy=identified||words;
      if(hero){
        const mw=Math.round(rects.mist[2]*PHOTO_W),mh=Math.ceil(rects.mist[3]*PHOTO_H);
        const style=[mw,mh,revision,imprint].join('|');
        const mk=style+'|'+posterRole+'|'+hero;
        if(mistKey!==mk||!mist.has){
          const reflow=mist.has&&style!==lastStyle;
          if(seek||reflow)clearPair(mist);
          const gap=next&&index>=0?(next.t-t)/Math.max(.5,Math.abs(clock.rate)):Infinity;
          mistSpan=Math.max(.09,Math.min(.42,gap*.32));
          paint(mist,mw*2,mh*2,ctx=>{
            ctx.scale(2,2);display=letter.dewMask(ctx,mw,mh,hero,asTitle,imprint);
          },now,!seek&&!reflow);
          lastStyle=style;mistKey=mk;blanking=false;counts.inscriptions++;
        }
      }else if(mist.has){
        if(!settings.showLyrics||seek||blanking&&now-mist.start>=mistSpan){
          clearPair(mist);mistKey='';blanking=false;
        }else if(!blanking){
          const c=mist.slots[mist.index].canvas;
          paint(mist,c.width,c.height,ctx=>{ctx.fillStyle='#000';ctx.fillRect(0,0,c.width,c.height);},now,true);
          mistKey='';blanking=true;mistSpan=.4;
        }
      }
      seek=false;
      if(settings.showNowPlaying&&art){
        if(artDone!==art||!sleeve.has){paint(sleeve,WIDTH*scale,HEIGHT*scale,ctx=>book.paint(ctx,art),now,true);artDone=art;counts.jackets++;}
      }else{clearPair(sleeve);artDone=null;}
    }
    function layers(now,paint){
      if(sleeve.has)paint(sleeve,rects.sleeve,easing((now-sleeve.start)/.55),.49);
      if(copy.has)paint(copy,rects.copy,1,.76);
    }
    function flat(ctx,w,h,f,now,brightness,frost){
      layers(now,(p,r,t,light)=>{
        const x=(r[0]-f[0])/f[2]*w,y=(r[1]-f[1])/f[3]*h,rw=r[2]/f[2]*w,rh=r[3]/f[3]*h;
        ctx.save();
        if(p===sleeve){
          ctx.imageSmoothingEnabled=true;ctx.imageSmoothingQuality='high';ctx.globalAlpha=t;
          ctx.drawImage(book.flat(p.slots[p.index],light*brightness),x,y,rw,rh);ctx.restore();return;
        }
        const weight=Math.min(1,Math.pow(light*brightness,1/2.2));
        if(t<1&&p.prev){ctx.globalAlpha=(1-t)*weight;ctx.drawImage(p.prev.canvas,x,y,rw,rh);}
        ctx.globalAlpha=t*weight;ctx.drawImage(p.slots[p.index].canvas,x,y,rw,rh);ctx.restore();
      });
      if(mist.has){
        const r=rects.mist,x=(r[0]-f[0])/f[2]*w,y=(r[1]-f[1])/f[3]*h,rw=r[2]/f[2]*w,rh=r[3]/f[3]*h,t=sat((now-mist.start)/mistSpan);
        ctx.save();
        if(mist.prev&&t<.43){ctx.globalAlpha=1-easing(t/.43);ctx.filter='blur('+t*rh*.05+'px)';ctx.drawImage(letter.flatFog(mist.prev,frost),x,y,rw,rh);}
        const focus=easing((t-.4)/.55);
        ctx.filter=focus<1?'blur('+(1-focus)*rh*.025+'px)':'none';
        ctx.globalAlpha=focus;ctx.drawImage(letter.flatFog(mist.slots[mist.index],frost),x,y,rw,rh);ctx.restore();
      }
    }
    function gpu(gl,makeProgram,uniform,bind,texture){
      const program=makeProgram(fragment,vertex),cache=new WeakMap(),empty=texture();
      gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,1,1,0,gl.RGBA,gl.UNSIGNED_BYTE,new Uint8Array(4));
      function tex(slot){
        if(!slot)return empty;
        let entry=cache.get(slot);
        if(!entry){entry={tex:texture(),rev:-1};cache.set(slot,entry);}
        if(entry.rev!==slot.rev){
          gl.bindTexture(gl.TEXTURE_2D,entry.tex);
          gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,slot.canvas);
          // Mip the opaque three-channel print mask to keep fine serifs stable at small scales.
          if(mist.slots.includes(slot)){
            gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR_MIPMAP_LINEAR);
            gl.generateMipmap(gl.TEXTURE_2D);
          }
          entry.rev=slot.rev;counts.uploads++;
        }
        return entry.tex;
      }
      let coverTex=null,coverSlot=null,coverRev=-1;
      const aniso=gl.getExtension('EXT_texture_filter_anisotropic');
      const scatter=makeProgram('#version 300 es\nprecision highp float;uniform highp sampler2D uSleeve;uniform vec2 uForm;in vec2 vUV;out vec4 color;void main(){vec4 p=texture(uSleeve,vUV);color=vec4(p.rgb*uForm.y,p.a)*uForm.x;}',vertex);
      function material(program){
        const slot=sleeve.slots[sleeve.index],c=slot.canvas;
        gl.activeTexture(gl.TEXTURE5);
        if(!coverTex){
          coverTex=texture();gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR_MIPMAP_LINEAR);
          if(aniso)gl.texParameterf(gl.TEXTURE_2D,aniso.TEXTURE_MAX_ANISOTROPY_EXT,Math.min(4,gl.getParameter(aniso.MAX_TEXTURE_MAX_ANISOTROPY_EXT)));
        }
        bind(program,'uSleeve',coverTex,5);
        if(coverSlot!==slot||coverRev!==slot.rev){
          gl.texImage2D(gl.TEXTURE_2D,0,gl.SRGB8_ALPHA8,c.width,c.height,0,gl.RGBA,gl.UNSIGNED_BYTE,book.premultiplied(c));
          gl.generateMipmap(gl.TEXTURE_2D);coverSlot=slot;coverRev=slot.rev;counts.uploads++;
        }
      }
      function bindSleeve(glass,now,f,brightness){
        const t=sleeve.has?easing((now-sleeve.start)/.55):0;
        uniform(glass,'uSleeveState',t,.49*brightness);if(t<=0)return;
        material(glass);
        const r=rects.sleeve;
        uniform(glass,'uSleeveViewport',(r[0]-f[0])/f[2],(r[1]-f[1])/f[3],r[2]/f[2],r[3]/f[3]);
      }
      function transfer(src,dst,b){
        gl.bindFramebuffer(gl.READ_FRAMEBUFFER,src.framebuffer);gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,dst.framebuffer);
        gl.blitFramebuffer(...b,...b,gl.COLOR_BUFFER_BIT,gl.NEAREST);
      }
      function scatterPrint(target,spare,now,f,brightness){
        const t=sleeve.has?easing((now-sleeve.start)/.55):0;
        if(t<=0)return null;
        const r=rects.sleeve,w=target.width,h=target.height;
        const x=(r[0]-f[0])/f[2],y=(r[1]-f[1])/f[3],rw=r[2]/f[2],rh=r[3]/f[3];
        const b=[Math.max(0,Math.floor(x*w)-1),Math.max(0,Math.floor((1-y-rh)*h)-1),Math.min(w,Math.ceil((x+rw)*w)+1),Math.min(h,Math.ceil((1-y)*h)+1)];
        if(b[0]>=b[2]||b[1]>=b[3])return null;
        // Preserve just the occupied tile. The normal glass PSF sees the print, not a coarse mip surrogate.
        transfer(target,spare,b);
        gl.bindFramebuffer(gl.FRAMEBUFFER,target.framebuffer);gl.viewport(0,0,w,h);
        gl.useProgram(scatter.program);uniform(scatter,'uFrame',...f);uniform(scatter,'uRect',...r);uniform(scatter,'uForm',t,.49*brightness);
        material(scatter);gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
        gl.drawArrays(gl.TRIANGLES,0,6);gl.disable(gl.BLEND);
        return b;
      }
      function drawInk(f,brightness,soft=0){
        if(!copy.has)return;
        gl.useProgram(program.program);uniform(program,'uFrame',...f);uniform(program,'uInkSpread',soft);
        gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
        bind(program,'uBefore',empty,0);bind(program,'uAfter',tex(copy.slots[copy.index]),1);
        uniform(program,'uRect',...rects.copy);uniform(program,'uFade',1);uniform(program,'uLamp',.76*brightness);
        gl.drawArrays(gl.TRIANGLES,0,6);gl.disable(gl.BLEND);
      }
      function bindMist(glass,now,f){
        uniform(glass,'uMistOn',mist.has?1:0);
        if(!mist.has)return;
        gl.activeTexture(gl.TEXTURE3);
        const r=rects.mist,t=sat((now-mist.start)/mistSpan);
        const from=tex(t<1?mist.prev:null),to=tex(mist.slots[mist.index]);
        bind(glass,'uMistBefore',from,3);bind(glass,'uMistAfter',to,4);
        uniform(glass,'uMistViewport',(r[0]-f[0])/f[2],(r[1]-f[1])/f[3],r[2]/f[2],r[3]/f[3]);
        uniform(glass,'uRailV',1-(.173-f[1])/f[3]);
        uniform(glass,'uMistPhase',t);
      }
      return {drawInk,bindMist,bindSleeve,scatterPrint,transfer};
    }
    function whenReady(){
      if(meta.title||meta.artist||meta.album)letter.loadFace();
      return Promise.all([pendingCover,letter.whenReady()]);
    }
    function state(){
      const isTitle=posterRole==='title';
      return {copy:copy.has||mist.has,plaque:copy.has||isTitle,fog:mist.has,cover:sleeve.has,
        text:lastCopy,line:lastLine,rects,posterRole,heroLines:posterRole?display.lines:[],
        titleSize:isTitle?display.lyricSize:copy.has?metrics.titleSize:0,
        lyricSize:lastLine?display.lyricSize:0,face:posterRole?display.face:'',
        writing:posterRole?'horizontal':'',fontRevision:letter.fontRevision(),
        titleLines:isTitle?display.lines:copy.has?metrics.lines:[],byline:copy.has?metrics.credit:'',
        verseLines:lastLine?display.lines:[],...counts};
    }
    const posterBottom=()=>mist.has||copy.has?rects.mist[1]+rects.mist[3]:0;
    return {receive,tick,gpu,flat,whenReady,inkVisible:()=>copy.has,posterBottom,state};
  }
  const vertex='#version 300 es\n'+[
    'precision highp float;uniform vec4 uFrame,uRect;out vec2 vUV;',
    'void main(){const vec2 p[6]=vec2[6](vec2(0,0),vec2(1,0),vec2(0,1),vec2(0,1),vec2(1,0),vec2(1,1));',
    'vUV=p[gl_VertexID];vec2 scene=(uRect.xy+vUV*uRect.zw-uFrame.xy)/uFrame.zw;gl_Position=vec4(scene*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);}'
  ].join('\n');
  const fragment='#version 300 es\n'+[
    'precision highp float;uniform sampler2D uBefore,uAfter;uniform float uFade,uLamp,uInkSpread;in vec2 vUV;out vec4 color;',
    'vec4 pigment(sampler2D s,vec2 p){vec4 t=texture(s,p);return vec4(pow(t.rgb,vec3(2.2))*t.a,t.a);}',
    'vec4 linearInk(sampler2D s){vec4 t=pigment(s,vUV);if(uInkSpread<=0.)return t;vec2 d=uInkSpread/vec2(textureSize(s,0));return t*.4+.15*(pigment(s,vUV+vec2(d.x,0))+pigment(s,vUV-vec2(d.x,0))+pigment(s,vUV+vec2(0,d.y))+pigment(s,vUV-vec2(0,d.y)));}',
    'void main(){vec4 ink=linearInk(uAfter);if(uFade<1.)ink=mix(linearInk(uBefore),ink,uFade);color=vec4(ink.rgb*uLamp,ink.a);}'
  ].join('\n');
  window.rainShopMedia=Object.freeze({create,parseLrc,lineAt,layout});
})();
