(() => {
  const results=[],original={...settings};
  const check=(passed,label)=>results.push({passed:Boolean(passed),label});
  check(settings.spectrumMirror===true,'wallpaper mirroring defaults to enabled');
  for (const count of [31,32]) for (const mode of ['bars','line','area','dots']) for (const direction of ['up','down','mirror']) {
    for (const mirror of [true,false]) {
      updateSettings({...museWallpaperDefaults,barCount:count,displayMode:mode,direction,spectrumMirror:mirror,
        releaseMs:0,showNowPlaying:false,showCover:false,showLyrics:false,spectrumGlow:0,showBaseline:false,
        baseline:50,plotHeight:30,plotWidth:80,spectrumPalette:'gradient'});
      receiveAudio({streamId:'wallpaper-mirror-probe',bands:Array.from({length:256},(_,i)=>(i+1)/256)});
      previousFrame=-Infinity; render(performance.now());
      const symmetric=heights.every((v,i)=>Math.abs(v-heights[heights.length-1-i])<1e-8);
      if (!mirror) {check(!symmetric,`${count}/${mode}/${direction}: original band order restored`);continue;}
      const pixels=context.getImageData(0,0,canvas.width,canvas.height).data;
      let errors=0,visible=0;
      for(let y=0;y<canvas.height;y++)for(let x=0;x<Math.floor(canvas.width/2);x++) {
        const a=(y*canvas.width+x)*4,b=(y*canvas.width+canvas.width-1-x)*4;
        if(pixels[a+3]||pixels[b+3]) {
          visible++;
          for(let c=0;c<4;c++) {
            const difference=c===3?Math.abs(pixels[a+3]-pixels[b+3])
              :Math.abs(pixels[a+c]*pixels[a+3]-pixels[b+c]*pixels[b+3])/255;
            if(difference>4)errors++;
          }
        }
      }
      check(symmetric && visible>0 && errors===0,`${count}/${mode}/${direction}: frequency and RGBA pixels mirror`);
    }
  }
  updateSettings(original);
  return results;
})();
