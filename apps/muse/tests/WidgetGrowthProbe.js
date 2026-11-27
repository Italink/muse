(() => {
  const original = {...settings};
  const results = [];
  for (const layout of ['linear','radial']) {
    for (const mode of ['bars','line','area','dots']) {
      for (const mirror of [false,true]) {
        const directions = layout === 'linear' ? ['up','down','both'] : ['in','out','both'];
        for (const direction of directions) {
          applySettings({...museWidgetDefaults,spectrumLayout:layout,spectrumMode:mode,spectrumMirror:mirror,
            linearDirection:direction,ringDirection:direction,baseline:50,bidirectionalBaseline:50,
            ringRadius:50,spectrumHeight:100,barCount:32,barWidth:60,lineWidth:1,
            bloomStrength:0,showBaseline:false,spectrumReleaseMs:0,spectrumGain:1,amplitudeCurve:1});
          receiveAudio({streamId:'growth-regression',bands:Array.from({length:128},(_,i)=>.45+.4*i/127)});
          updateLevels(16,true);
          paint();
          const g = museWidgetGeometry;
          const data = museWidgetRenderer.readPixels().data;
          let negative = 0, positive = 0, hole = 0;
          for (let y=0;y<canvas.height;y++) for (let x=0;x<canvas.width;x++) {
            if (data[(y*canvas.width+x)*4+3] < 32) continue;
            const distance = layout === 'linear' ? (y+.5)/ratio-g.base
              : Math.hypot((x+.5)/ratio-g.cx,(y+.5)/ratio-g.cy)-g.radius;
            if (distance < -4) negative++;
            if (distance > 4) positive++;
            if (layout === 'radial' && distance+g.radius < 1) hole++;
          }
          const inward = direction === 'up' || direction === 'in';
          const passed = direction === 'both' ? negative > 0 && positive > 0
            : inward ? negative > 0 && positive === 0 : positive > 0 && negative === 0;
          results.push({label:`${layout}/${mode}/${direction}/mirror=${mirror}`,passed:passed && hole===0,
            negative,positive,hole});
        }
      }
    }
  }
  applySettings(original);
  return results;
})();
