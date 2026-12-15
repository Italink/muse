(() => {
  'use strict';
  const width=480,height=566,scale=2,paperSize=768;
  const foot=[244,534],principal=[-1456,213],focal=4200,unit=374,distance=focal/unit;
  const yaw=2.5*Math.PI/180,lean=2.6*Math.PI/180;
  const cy=Math.cos(yaw),sy=Math.sin(yaw),cl=Math.cos(lean),sl=Math.sin(lean);

  // Off-axis camera: the object is on the right, not at the centre of the photograph.
  // v runs upwards from the sill. Depth measures distance behind the printed face.
  function project(u,v,depth=0){
    const dz=(u-.5)*sy+v*cy*sl+depth*cy*cl,k=focal/(distance+dz);
    const x=(foot[0]-principal[0])/unit+(u-.5)*cy-v*sy*sl-depth*sy*cl;
    const y=(principal[1]-foot[1])/unit+v*cl-depth*sl;
    return [principal[0]+x*k,principal[1]-y*k];
  }
  const quad=z=>[project(0,1,z),project(1,1,z),project(1,0,z),project(0,0,z)];
  const front=quad(0),back=quad(.012);
  function inverseQuad([a,b,c,d]){
    const x=b[0]-c[0],y=b[1]-c[1],s=d[0]-c[0],t=d[1]-c[1];
    const h=a[0]-b[0]+c[0]-d[0],k=a[1]-b[1]+c[1]-d[1],det=x*t-s*y;
    const g=(h*t-k*s)/det,j=(x*k-y*h)/det;
    const A=b[0]-a[0]+g*b[0],B=d[0]-a[0]+j*d[0],C=a[0];
    const D=b[1]-a[1]+g*b[1],E=d[1]-a[1]+j*d[1],F=a[1];
    return [E-F*j,C*j-B,B*F-C*E,F*g-D,A-C*g,C*D-A*F,D*j-E*g,B*g-A*j,A*E-B*D];
  }
  const inv=inverseQuad(front);
  const bounds=axis=>front.map(p=>p[axis]*scale);
  const bx=Math.floor(Math.min(...bounds(0)))-2,by=Math.floor(Math.min(...bounds(1)))-2;
  const bw=Math.ceil(Math.max(...bounds(0)))-bx+2,bh=Math.ceil(Math.max(...bounds(1)))-by+2;
  let paper,tile,tileData,lut;
  function scratch(w,h,read=false){
    const c=document.createElement('canvas');c.width=w;c.height=h;
    return c.getContext('2d',{willReadFrequently:read});
  }
  function grad(ctx,x,y,a,b,stops){
    const g=ctx.createLinearGradient(x,y,a,b);
    for(const [p,color] of stops)g.addColorStop(p,color);
    return g;
  }
  function path(ctx,pts){
    ctx.beginPath();ctx.moveTo(...pts[0]);for(let i=1;i<pts.length;i++)ctx.lineTo(...pts[i]);ctx.closePath();
  }
  function preparePaper(image){
    paper??=scratch(paperSize,paperSize,true);
    const s=paperSize,n=Math.min(image.naturalWidth,image.naturalHeight);
    paper.fillStyle='#393a36';paper.fillRect(0,0,s,s);
    paper.imageSmoothingEnabled=true;paper.imageSmoothingQuality='high';
    paper.drawImage(image,(image.naturalWidth-n)/2,(image.naturalHeight-n)/2,n,n,0,0,s,s);
    paper.fillStyle=grad(paper,s*.2,0,s*.78,s,[[0,'rgba(223,206,167,.075)'],[.26,'rgba(212,198,173,.026)'],[.69,'rgba(44,39,32,.028)'],[1,'rgba(18,16,15,.15)']]);
    paper.fillRect(0,0,s,s);
    paper.fillStyle=grad(paper,0,0,s*.046,0,[[0,'rgba(221,207,177,.16)'],[.12,'rgba(123,112,93,.11)'],[.30,'rgba(14,14,13,.16)'],[.55,'rgba(15,15,14,.05)'],[1,'rgba(12,12,11,0)']]);
    paper.fillRect(0,0,s*.046,s);
    const pixels=paper.getImageData(0,0,s,s).data;
    // Fixed paper tooth follows the print through projection and refraction.
    let seed=74123;
    for(let i=0;i<pixels.length;i+=4){
      seed=(Math.imul(1664525,seed)+1013904223)>>>0;
      const fiber=(seed/4294967296-.5)*12;
      pixels[i]+=fiber;pixels[i+1]+=fiber;pixels[i+2]+=fiber*.94;
    }
    return pixels;
  }
  function projectPrint(ctx,img){
    const src=preparePaper(img),n=paperSize;
    tile??=scratch(bw,bh);tileData??=tile.createImageData(bw,bh);
    const dst=tileData.data,[a,b,c,d,e,f,g,h,k]=inv,x=(bx+.5)/scale;
    for(let row=0,i=0;row<bh;row++){
      const y=(by+row+.5)/scale;
      let u=a*x+b*y+c,v=d*x+e*y+f,z=g*x+h*y+k;
      for(let col=0;col<bw;col++,i+=4,u+=a/scale,v+=d/scale,z+=g/scale){
        const iz=n/z,s=Math.max(0,Math.min(n-1.001,u*iz-.5)),t=Math.max(0,Math.min(n-1.001,v*iz-.5));
        const ix=s|0,iy=t|0,fx=s-ix,fy=t-iy,p0=(iy*n+ix)*4,p1=p0+n*4;
        for(let ch=0;ch<3;ch++){
          const ab=src[p0+ch]+fx*(src[p0+4+ch]-src[p0+ch]),cd=src[p1+ch]+fx*(src[p1+4+ch]-src[p1+ch]);
          dst[i+ch]=ab+fy*(cd-ab);
        }
        dst[i+3]=255;
      }
    }
    // Extend the print past the cut, then let a single contour define coverage. No triangle seams.
    tile.putImageData(tileData,0,0);
    ctx.save();path(ctx,front);ctx.clip();ctx.drawImage(tile.canvas,bx/scale,by/scale,bw/scale,bh/scale);ctx.restore();
  }
  function shadeContact(ctx){
    const l=front[3],r=front[2],length=Math.hypot(r[0]-l[0],r[1]-l[1]);
    ctx.save();ctx.translate((l[0]+r[0])*.5,(l[1]+r[1])*.5);
    ctx.rotate(Math.atan2(r[1]-l[1],r[0]-l[0]));
    for(const [dx,dy,rx,ry,a] of [[4,1,length*.57,9,.36],[1,1,length*.515,3.9,.80]]){
      ctx.save();ctx.translate(dx,dy);ctx.scale(rx,ry);
      const s=ctx.createRadialGradient(0,0,0,0,0,1);
      s.addColorStop(0,'rgba(15,11,9,'+a+')');s.addColorStop(.77,'rgba(15,11,9,'+a*.76+')');s.addColorStop(1,'rgba(15,11,9,0)');
      ctx.fillStyle=s;ctx.fillRect(-1,-1,2,2);ctx.restore();
    }
    ctx.restore();
  }
  function discPath(ctx,r){
    const pts=[];for(let i=0;i<144;i++){
      const t=i*(2*Math.PI/144);pts.push(project(.505+r*Math.cos(t),.641+r*Math.sin(t),.009));
    }
    path(ctx,pts);
  }
  function paint(ctx,img){
    ctx.save();ctx.scale(scale,scale);shadeContact(ctx);
    ctx.save();discPath(ctx,.481);ctx.clip();
    ctx.fillStyle=grad(ctx,120,116,344,182,[[0,'#232424'],[.23,'#202126'],[.34,'#57524a'],[.38,'#918166'],[.45,'#393837'],[.62,'#121518'],[.87,'#2b302f'],[1,'#171a1e']]);
    ctx.fillRect(0,0,width,height);
    for(let i=0;i<25;i++){
      discPath(ctx,.48-i*.0051);
      ctx.strokeStyle=i%6?'rgba(166,162,146,.19)':'rgba(224,208,176,.38)';
      ctx.lineWidth=i%6?.54:.84;ctx.stroke();
    }
    ctx.restore();
    path(ctx,back);ctx.fillStyle='#322e27';ctx.fill();
    path(ctx,[back[0],front[0],front[3],back[3]]);
    ctx.fillStyle=grad(ctx,0,front[0][1],0,front[3][1],[[0,'#79715f'],[.57,'#504a40'],[1,'#39342e']]);ctx.fill();
    projectPrint(ctx,img);
    const [tl,tr,br,bl]=front;
    ctx.save();path(ctx,front);ctx.clip();ctx.lineJoin='round';
    ctx.beginPath();ctx.moveTo(...bl);ctx.lineTo(...tl);ctx.lineTo(...tr);
    ctx.strokeStyle=grad(ctx,tl[0],tl[1],br[0],br[1],[[0,'rgba(216,204,172,.55)'],[.55,'rgba(204,191,162,.30)'],[1,'rgba(167,151,125,.19)']]);ctx.lineWidth=1.35;ctx.stroke();
    ctx.beginPath();ctx.moveTo(...tr);ctx.lineTo(...br);ctx.lineTo(...bl);ctx.strokeStyle='rgba(44,39,32,.65)';ctx.lineWidth=1.3;ctx.stroke();
    ctx.restore();ctx.restore();
  }
  function premultiplied(canvas){
    if(!lut){
      lut=new Uint8Array(65536);
      for(let a=0;a<256;a++)for(let c=0;c<256;c++){
        const v=c/255,lin=(v<=.04045?v/12.92:((v+.055)/1.055)**2.4)*a/255;
        lut[a*256+c]=Math.round(255*(lin<=.0031308?12.92*lin:1.055*lin**(1/2.4)-.055));
      }
    }
    const p=canvas.getContext('2d').getImageData(0,0,canvas.width,canvas.height).data;
    for(let i=0;i<p.length;i+=4){
      const a=p[i+3];if(a===255||a===0)continue;
      const j=a<<8;p[i]=lut[j+p[i]];p[i+1]=lut[j+p[i+1]];p[i+2]=lut[j+p[i+2]];
    }
    return p;
  }
  function flat(slot,light){
    if(slot.litRev===slot.rev&&slot.litGain===light)return slot.lit.canvas;
    const c=slot.canvas,t=slot.lit??=scratch(c.width,c.height);
    t.clearRect(0,0,c.width,c.height);t.filter='brightness('+Math.pow(light,1/2.2)+')';t.drawImage(c,0,0);t.filter='none';
    slot.litRev=slot.rev;slot.litGain=light;return t.canvas;
  }
  window.rainSleeve=Object.freeze({width,height,scale,footY:foot[1],sillY:367/576,project,paint,premultiplied,flat});
})();
