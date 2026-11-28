(() => {
  'use strict';
  window.rainShopDemo=()=>{
    const c=document.createElement('canvas');c.width=c.height=512;
    const g=c.getContext('2d');
    g.fillStyle='#d5c6a7';g.fillRect(0,0,512,512);
    g.fillStyle='#252e2c';g.font='600 12px Arial';g.fillText('NIGHT FERRY TRIO',26,34);
    g.textAlign='right';g.fillText('NF — 03',486,34);g.textAlign='left';
    g.fillRect(25,47,462,1.5);
    g.font='italic 69px Georgia';g.fillText('Rain in Mono',23,119);
    const sky=g.createLinearGradient(0,141,0,488);
    sky.addColorStop(0,'#647e79');sky.addColorStop(.6,'#203f40');sky.addColorStop(1,'#14292e');
    g.fillStyle=sky;g.fillRect(25,143,462,341);g.save();
    g.beginPath();g.rect(25,143,462,341);g.clip();
    g.fillStyle='#cf7950';g.beginPath();g.arc(324,257,86,0,Math.PI*2);g.fill();
    g.fillStyle='#dfae7f';g.beginPath();g.ellipse(322,247,69,66,-.19,Math.PI*1.18,Math.PI*1.74);g.lineTo(328,233);g.fill();
    g.fillStyle='#233f3d';g.fillRect(25,293,462,191);
    for(let i=0;i<78;i++){
      const y=291+i*2.66;
      g.strokeStyle=i%5===1?'#a9906c':i%3===0?'#70918a':'#355652';
      g.lineWidth=i%4===0?1.4:.68;g.beginPath();
      for(let x=18;x<=490;x+=3){
        const wave=Math.sin(x*.016+i*.10)*Math.cos(x*.026-i*.11)*(6+11*i/77)+Math.cos(x*.011+i*.14)*5;
        if(x===18)g.moveTo(x,y+wave);else g.lineTo(x,y+wave);
      }g.stroke();
    }g.restore();
    g.fillStyle='#34423c';g.font='10px Arial';g.fillText('AFTER RAIN     /     SESSIONS IN MONO',26,502);
    const words=['把最后一盏灯，留给晚归的人','雨停在唱针落下的地方','街角的回声，慢了半拍','一扇窗，收留了整夜的蓝','把最后一盏灯，留给晚归的人','夜色沿着旧唱片轻轻转'];
    const lyrics=Array.from({length:30},(_,i)=>'['+String(Math.floor(i*6/60)).padStart(2,'0')+':'+String(i*6%60).padStart(2,'0')+'.00]'+words[i%words.length]).join('\n');
    return {version:1,type:'media',title:'慢转的街灯',artist:'夜航三重奏',album:'Rain in Mono',cover:c.toDataURL('image/png'),lyrics,lyricsResolved:true};
  };
})();
