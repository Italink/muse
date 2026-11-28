(() => {
  const canvas=document.createElement('canvas');
  const gl=canvas.getContext('webgl2');
  if(!gl)throw new Error('Geometry probe requires WebGL2');
  const vertex=window.rainBokeh.vertex.replace('void main() {','out vec4 vGeometry;\nvoid main() {').replace(/\}\s*$/,'vGeometry=gl_Position;\n}');
  const compile=(type,source)=>{const shader=gl.createShader(type);gl.shaderSource(shader,source);gl.compileShader(shader);if(!gl.getShaderParameter(shader,gl.COMPILE_STATUS))throw new Error(gl.getShaderInfoLog(shader));return shader;};
  const vs=compile(gl.VERTEX_SHADER,vertex);
  const fs=compile(gl.FRAGMENT_SHADER,'#version 300 es\nprecision highp float;out vec4 color;void main(){color=vec4(0);}');
  const program=gl.createProgram();gl.attachShader(program,vs);gl.attachShader(program,fs);
  gl.transformFeedbackVaryings(program,['vGeometry'],gl.INTERLEAVED_ATTRIBS);gl.linkProgram(program);
  if(!gl.getProgramParameter(program,gl.LINK_STATUS))throw new Error(gl.getProgramInfoLog(program));
  gl.useProgram(program);
  const vao=gl.createVertexArray();gl.bindVertexArray(vao);
  const input=gl.createBuffer();gl.bindBuffer(gl.ARRAY_BUFFER,input);gl.bufferData(gl.ARRAY_BUFFER,window.rainBokeh.createData(),gl.STATIC_DRAW);
  for(let i=0;i<3;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,4,gl.FLOAT,false,48,i*16);gl.vertexAttribDivisor(i,1);}
  const count=window.rainLightPatches.length;
  const buffer=gl.createBuffer();gl.bindBuffer(gl.TRANSFORM_FEEDBACK_BUFFER,buffer);gl.bufferData(gl.TRANSFORM_FEEDBACK_BUFFER,count*6*16,gl.DYNAMIC_READ);
  const feedback=gl.createTransformFeedback();gl.bindTransformFeedback(gl.TRANSFORM_FEEDBACK,feedback);gl.bindBufferBase(gl.TRANSFORM_FEEDBACK_BUFFER,0,buffer);
  const texture=gl.createTexture();gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,texture);
  gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.NEAREST);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.NEAREST);
  const uniform=(key,...values)=>gl['uniform'+values.length+'f'](gl.getUniformLocation(program,key),...values);
  gl.uniform1i(gl.getUniformLocation(program,'uBands'),0);
  uniform('uResolution',1200,675);uniform('uTime',7.2);uniform('uDepth',.85);uniform('uBrightness',1);uniform('uPhotoAspect',1672/941);
  uniform('uPhotoFrame',0,0,1,1);
  uniform('uPlot',.5,.25,1,.22);uniform('uCount',96);uniform('uCityMode',1);uniform('uCityStrength',.85);uniform('uReflection',0);uniform('uReflectionGain',.75);
  const capture=(amplitude,pulse)=>{
    gl.texImage2D(gl.TEXTURE_2D,0,gl.R8,256,1,0,gl.RED,gl.UNSIGNED_BYTE,new Uint8Array(256).fill(Math.round(amplitude*255)));
    uniform('uAccent',pulse);
    gl.enable(gl.RASTERIZER_DISCARD);gl.beginTransformFeedback(gl.TRIANGLES);gl.drawArraysInstanced(gl.TRIANGLES,0,6,count);gl.endTransformFeedback();gl.disable(gl.RASTERIZER_DISCARD);
    const result=new Float32Array(count*6*4);gl.getBufferSubData(gl.TRANSFORM_FEEDBACK_BUFFER,0,result);
    if(gl.getError()!==gl.NO_ERROR)throw new Error('Transform feedback geometry readback failed');
    return result;
  };
  const quiet=capture(0,0),accent=capture(.6,1);
  let maximum=0;for(let i=0;i<quiet.length;i++){if(!Number.isFinite(quiet[i])||!Number.isFinite(accent[i]))throw new Error('Invalid captured geometry');maximum=Math.max(maximum,Math.abs(quiet[i]-accent[i]));}
  const result={capturedVertices:count*6,maxAudioDrivenCoordinateDelta:maximum,photographLookups:[...window.rainGlassShaders.scene.matchAll(/texture\s*\(\s*uCity\s*,/g)].length};
  gl.getExtension('WEBGL_lose_context')?.loseContext();
  return result;
})()
