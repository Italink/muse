(() => {
  const canvas=document.createElement('canvas');canvas.width=768;canvas.height=432;
  const gl=canvas.getContext('webgl2');
  const modern=window.rainGlassShaders.scene.includes('streetFlowPulse');
  const call=modern?'streetFlowPulse(imageUV,uPulse,linearPhoto)*groundReceiver(imageUV)':'streetReflections(imageUV,linearPhoto)';
  const source=window.rainGlassShaders.scene.replace('uniform float uSceneTime;','uniform float uSceneTime;\nuniform float uPulse;').replace('fragColor = vec4(color,1.0);',`vec2 imageUV=uPhotoFrame.xy+photographUV*uPhotoFrame.zw;vec3 linearPhoto=pow(photograph,vec3(2.2))*.85;fragColor=vec4(${call}*24.0,1.0);`);
  const compile=(type,text)=>{const shader=gl.createShader(type);gl.shaderSource(shader,text);gl.compileShader(shader);if(!gl.getShaderParameter(shader,gl.COMPILE_STATUS))throw new Error(gl.getShaderInfoLog(shader));return shader;};
  const program=gl.createProgram();gl.attachShader(program,compile(gl.VERTEX_SHADER,window.rainGlassShaders.vertex));gl.attachShader(program,compile(gl.FRAGMENT_SHADER,source));gl.linkProgram(program);if(!gl.getProgramParameter(program,gl.LINK_STATUS))throw new Error(gl.getProgramInfoLog(program));
  gl.useProgram(program);gl.bindVertexArray(gl.createVertexArray());gl.viewport(0,0,768,432);gl.disable(gl.DITHER);
  const texture=gl.createTexture();gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,texture);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,window.rainCityPhoto);
  gl.uniform1i(gl.getUniformLocation(program,'uCity'),0);gl.uniform4f(gl.getUniformLocation(program,'uPhotoFrame'),0,0,1,1);
  const capture=(pulse,time)=>{
    gl.uniform1f(gl.getUniformLocation(program,'uPulse'),pulse);gl.uniform1f(gl.getUniformLocation(program,'uSceneTime'),time);gl.drawArrays(gl.TRIANGLES,0,3);
    const pixels=new Uint8Array(768*432*4);gl.readPixels(0,0,768,432,gl.RGBA,gl.UNSIGNED_BYTE,pixels);
    let energy=0,x=0,y=0,r=0,g=0,b=0;
    for(let row=0;row<432;row++)for(let col=0;col<768;col++){const i=(row*768+col)*4,w=pixels[i]+pixels[i+1]+pixels[i+2];energy+=w;x+=w*(col+.5)/768;y+=w*(1-(row+.5)/432);r+=pixels[i];g+=pixels[i+1];b+=pixels[i+2];}
    x/=energy||1;y/=energy||1;
    const slope=pulse<3?-.48:-.25,dx=slope*768,dy=432,length=Math.hypot(dx,dy),tx=dx/length,ty=dy/length;
    let along=0,cross=0;
    for(let row=0;row<432;row++)for(let col=0;col<768;col++){const i=(row*768+col)*4,w=pixels[i]+pixels[i+1]+pixels[i+2],px=(col+.5)-x*768,py=(1-(row+.5)/432-y)*432;along+=w*(px*tx+py*ty)**2;cross+=w*(-px*ty+py*tx)**2;}
    return {energy,x,y,alongVariance:along/(energy||1),crossVariance:cross/(energy||1),redOverGreen:r/Math.max(1,g),blueFraction:b/Math.max(1,r+g+b)};
  };
  return {modern,goldFar:capture(0,7),goldNear:capture(0,13),redNear:capture(3,7),redFar:capture(3,13)};
})()
