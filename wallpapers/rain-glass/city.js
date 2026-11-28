(() => {
  'use strict';
  const photo = new Image();
  photo.addEventListener('load', () => window.dispatchEvent(new Event('rain-city-ready')));
  photo.src = window.rainCityImageURL;
  window.rainCityPhoto = photo;
  const environmentPhoto = new Image();
  environmentPhoto.addEventListener('load', () => window.dispatchEvent(new Event('rain-environment-ready')));
  environmentPhoto.src = window.rainEnvironmentImageURL;
  window.rainEnvironmentPhoto = environmentPhoto;
  window.createRainCity = function (aspect, settings) {
    if (!photo.complete || !photo.naturalWidth) return window.createRainCityProcedural(aspect, settings);
    const canvas = document.createElement('canvas');
    canvas.height = 1080; canvas.width = Math.round(canvas.height * aspect);
    const ctx = canvas.getContext('2d');
    const frame=window.rainShowroom.frame(aspect);
    ctx.fillStyle = '#171a26'; ctx.fillRect(0,0,canvas.width,canvas.height);
    ctx.drawImage(photo,frame[0]*photo.naturalWidth,frame[1]*photo.naturalHeight,frame[2]*photo.naturalWidth,frame[3]*photo.naturalHeight,0,0,canvas.width,canvas.height);
    if (settings.cityLights !== 1.2) {
      const pixels = ctx.getImageData(0,0,canvas.width,canvas.height);
      const exposure = settings.cityLights / 1.2;
      for (let i=0;i<pixels.data.length;i+=4) for(let c=0;c<3;c++) {
        const x = pixels.data[i+c]/255;
        const weight = Math.max(0,(Math.max(pixels.data[i],pixels.data[i+1],pixels.data[i+2])/255-.12)/.88);
        pixels.data[i+c] = Math.min(255,255*x*(1+(exposure-1)*weight));
      }
      ctx.putImageData(pixels,0,0);
    }
    return canvas;
  };
  window.createRainEnvironment = function () {
    if (environmentPhoto.complete && environmentPhoto.naturalWidth) return environmentPhoto;
    const canvas = document.createElement('canvas'); canvas.width=1536; canvas.height=768;
    const ctx = canvas.getContext('2d');
    let seed=73317;
    const random=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296);
    const sky=ctx.createLinearGradient(0,0,0,768);
    sky.addColorStop(0,'#0a1020'); sky.addColorStop(.4,'#152537'); sky.addColorStop(.65,'#344354'); sky.addColorStop(1,'#11121c');
    ctx.fillStyle=sky;ctx.fillRect(0,0,1536,768);
    const colors=['#FFD69A','#FFE9BB','#E8F2F5','#DAEDF0','#B99B6C','#EBA36E','#A7DCE8'];
    for(let i=0;i<120;i++) {
      const x=i/120*1536,top=210+random()*220,bw=8+random()*18;
      ctx.fillStyle='rgba(3,8,17,.7)';ctx.fillRect(x,top,bw,768-top);
      for(let y=top+5;y<710;y+=7+random()*7) for(let col=0;col<3;col++) {
        if(random()<.47)continue;
        ctx.fillStyle=colors[Math.floor(random()*colors.length)];ctx.globalAlpha=.25+random()*.75;
        ctx.fillRect(x+col*bw/3,y,1+random()*2,1+random()*3);
      }
    }
    ctx.globalAlpha=1;
    for(let i=0;i<280;i++) {
      const x=random()*1536,y=440+random()*245,r=1+random()*2.4;
      ctx.fillStyle=colors[Math.floor(random()*colors.length)];ctx.shadowColor=ctx.fillStyle;ctx.shadowBlur=3;
      ctx.beginPath();ctx.arc(x,y,r,0,Math.PI*2);ctx.fill();
    }
    return canvas;
  };
  window.createRainCityProcedural = function (aspect, settings) {
    const canvas = document.createElement('canvas');
    canvas.height = 900;
    canvas.width = Math.round(canvas.height * aspect);
    const ctx = canvas.getContext('2d');
    const w = canvas.width, h = canvas.height;
    let seed = 174719;
    const random = () => ((seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296);
    const glow = (x, y, radius, color, alpha) => {
      const gradient = ctx.createRadialGradient(x, y, 0, x, y, radius);
      gradient.addColorStop(0, color.replace('ALPHA', String(alpha)));
      gradient.addColorStop(.35, color.replace('ALPHA', String(alpha * .4)));
      gradient.addColorStop(1, color.replace('ALPHA', '0'));
      ctx.fillStyle = gradient;
      ctx.fillRect(x - radius, y - radius, radius * 2, radius * 2);
    };
    const sky = ctx.createLinearGradient(0, 0, w * .35, h);
    sky.addColorStop(0, '#101b28');
    sky.addColorStop(.48, '#243b4c');
    sky.addColorStop(.74, '#314552');
    sky.addColorStop(1, '#111d29');
    ctx.fillStyle = sky; ctx.fillRect(0, 0, w, h);
    glow(w * .74, h * .43, h * .66, 'rgba(115,151,164,ALPHA)', .18);
    glow(w * .4, h * .72, h * .42, 'rgba(197,147,91,ALPHA)', .12);
    ctx.save(); ctx.filter = 'blur(5px)';
    for (let i = 0; i < 38; i++) {
      const x = (i / 36 - .025) * w, bw = w * (.014 + random() * .028);
      const top = h * (.44 + random() * .21);
      ctx.fillStyle = i % 3 ? 'rgba(12,25,35,.42)' : 'rgba(20,33,44,.5)';
      ctx.fillRect(x, top, bw, h - top);
      for (let row = 0; row < 13; row++) for (let col = 0; col < 4; col++) {
        if (random() > .32) continue;
        ctx.fillStyle = random() > .6 ? 'rgba(211,171,113,.27)' : 'rgba(136,163,175,.2)';
        ctx.fillRect(x + bw * (.13 + col * .21), top + 10 + row * 15, Math.max(1, bw * .07), 3);
      }
    }
    ctx.restore();
    for (let i = 0; i < 92; i++) {
      const x = random() * w;
      const y = h * (.62 + random() * .21);
      const warm = random() > .24;
      const radius = h * (.004 + Math.pow(random(), 2) * .022);
      const strength = (.13 + random() * .29) * settings.cityLights;
      const color = warm ? 'rgba(237,179,107,ALPHA)' : 'rgba(144,193,207,ALPHA)';
      glow(x, y, radius * 3.2, color, strength * .5);
      ctx.beginPath(); ctx.arc(x, y, radius, 0, Math.PI * 2);
      ctx.fillStyle = color.replace('ALPHA', String(strength * .38)); ctx.fill();
      glow(x, y, radius * .8, color, strength * .7);
      if (i % 3 === 0) {
        const reflection = ctx.createLinearGradient(0, y + radius, 0, h);
        reflection.addColorStop(0, color.replace('ALPHA', String(strength * .17)));
        reflection.addColorStop(1, color.replace('ALPHA', '0'));
        ctx.fillStyle = reflection;
        ctx.save(); ctx.filter = 'blur(5px)';
        ctx.fillRect(x - radius * .55, y + radius, radius * 1.1, h - y);
        ctx.restore();
      }
    }
    const mist = ctx.createLinearGradient(0, h * .3, 0, h);
    mist.addColorStop(0, 'rgba(46,67,81,0)');
    mist.addColorStop(.5, 'rgba(69,88,97,.13)');
    mist.addColorStop(1, 'rgba(9,20,30,.28)');
    ctx.fillStyle = mist; ctx.fillRect(0, 0, w, h);
    return canvas;
  };
})();
