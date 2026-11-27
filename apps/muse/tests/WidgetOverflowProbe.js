(() => {
  const checks=[],original={...settings};
  const check=(passed,label)=>checks.push({passed:Boolean(passed),label});
  const configure=values=>{testHost.send({...museWidgetDefaults,...values});resize();levels.fill(1);paint();};
  const shape=g=>g.layout==='linear' ? [g.span,g.amplitude,g.base-testHost.padding,g.x-testHost.padding]
    : [g.radius,g.outer,g.amplitude,g.cx-testHost.padding,g.cy-testHost.padding];
  for (const layout of ['linear','radial']) {
    const values={spectrumLayout:layout,bloomStrength:0,spectrumHeight:100,showBaseline:false,padding:0,
      plotWidth:100,linearDirection:'both',ringDirection:'both',ringRadius:50};
    configure(values);
    const plain=shape(museWidgetGeometry),w=canvas.width,h=canvas.height;
    configure({...values,bloomStrength:200,bloomRadius:32});
    const padding=testHost.padding,shapeAfter=shape(museWidgetGeometry);
    check(padding>0 && canvas.width===w+Math.round(2*padding*ratio) && canvas.height===h+Math.round(2*padding*ratio),
      `${layout}: glow expands render viewport outside content dimensions`);
    check(plain.every((value,i)=>Math.abs(value-shapeAfter[i])<.001),
      `${layout}: body geometry remains unchanged by glow expansion`);
    const data=museWidgetRenderer.readPixels().data;
    let edge=0,outside=0;
    for(let y=0;y<canvas.height;y++) for(let x=0;x<canvas.width;x++) {
      const alpha=data[(y*canvas.width+x)*4+3];
      if(x===0 || y===0 || x===canvas.width-1 || y===canvas.height-1) edge=Math.max(edge,alpha);
      if(x<padding*ratio || y<padding*ratio || x>=canvas.width-padding*ratio || y>=canvas.height-padding*ratio) outside+=alpha;
    }
    check(outside>0,`${layout}: glow actually renders outside the original content bounds`);
    check(edge<=1,`${layout}: maximum glow fades before the expanded viewport edge`);
    configure({...values,bloomStrength:200,bloomRadius:2});
    check(testHost.padding>0 && testHost.padding<padding,`${layout}: radius automatically adjusts render padding`);
    configure({...values,bloomStrength:10,bloomRadius:32});const weak=testHost.padding;
    configure({...values,bloomStrength:200,bloomRadius:32});
    check(testHost.padding>=weak,`${layout}: stronger glow never reduces render padding`);
    configure(values);
    check(testHost.padding===0 && canvas.width===w && canvas.height===h,
      `${layout}: disabling glow restores the original viewport dimensions`);
    configure({...values,bloomStrength:100,showSpectrum:false});
    check(testHost.padding===0,`${layout}: hidden spectrum releases transparent overflow`);
  }
  check(settings.windowWidth===museWidgetDefaults.windowWidth && settings.ringWindowWidth===museWidgetDefaults.ringWindowWidth,
    'overflow does not rewrite saved layout dimensions');
  check(testHost.requests.some(message=>message.type==='renderPadding' && message.version===1),
    'package requests versioned render padding through Web Bridge');
  for (const layout of ['linear','radial']) for (const mode of ['bars','line','area','dots']) for (const mirror of [false,true]) {
    configure({spectrumLayout:layout,spectrumMode:mode,spectrumMirror:mirror,bloomStrength:200,bloomRadius:32,
      linearDirection:'both',ringDirection:'both',showBaseline:false});
    const data=museWidgetRenderer.readPixels().data,padding=testHost.padding*ratio;
    let outside=0,edge=0;
    for(let y=0;y<canvas.height;y++) for(let x=0;x<canvas.width;x++) {
      const a=data[(y*canvas.width+x)*4+3];
      if(x<padding || y<padding || x>=canvas.width-padding || y>=canvas.height-padding) outside+=a;
      if(!x || !y || x===canvas.width-1 || y===canvas.height-1) edge=Math.max(edge,a);
    }
    check(outside>0 && edge<=1 && museWidgetRenderer.gl.getError()===museWidgetRenderer.gl.NO_ERROR,
      `${layout}/${mode}/mirror=${mirror}: expanded glow fades cleanly at viewport edges`);
  }
  for (const layout of ['linear','radial']) {
    const key=layout==='linear' ? 'windowHeight' : 'ringWindowHeight';
    configure({spectrumLayout:layout,[key]:600,bloomStrength:200,bloomRadius:32});
    check(settings[key]===600 && Math.abs(height-2*testHost.padding-600)<.01,
      `${layout}: 600 pixel content height remains intact beneath glow overflow`);
    applySettings({[key]:620});resize();paint();
    check(settings[key]===600,`${layout}: offline setting validation clamps only above 600`);
    check(museWidgetRenderer.info.ready && museWidgetRenderer.readPixels().data.some(value=>value>0)
      && museWidgetRenderer.gl.getError()===museWidgetRenderer.gl.NO_ERROR,
      `${layout}: maximum height and maximum glow render without WebGL errors`);
  }
  testHost.send(original);
  return checks;
})();
