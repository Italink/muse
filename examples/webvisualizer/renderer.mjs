const vertexSource = `#version 300 es
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`;

const copySource = `#version 300 es
precision highp float;
uniform sampler2D uImage;
uniform float uExposure;
out vec4 fragColor;
void main() {
  fragColor = vec4(texelFetch(uImage, ivec2(gl_FragCoord.xy), 0).rgb * uExposure, 1.0);
}`;

export class ShaderRenderer {
  constructor(canvas, fragmentSource, onStatus) {
    this.canvas = canvas;
    this.fragmentSource = fragmentSource;
    this.onStatus = onStatus;
    this.lost = false;
    const gl = canvas.getContext('webgl2', {alpha: false, antialias: false, depth: false, powerPreference: 'high-performance'});
    if (!gl) throw new Error('此浏览器无法启用 WebGL2，请在 Edge 或 Chrome 中开启硬件加速后重试。');
    this.gl = gl;
    canvas.addEventListener('webglcontextlost', event => {
      event.preventDefault();
      this.lost = true;
      this.onStatus('图形设备暂时不可用，等待恢复…');
    });
    canvas.addEventListener('webglcontextrestored', () => {
      try {this.initialize(); this.lost = false; this.onStatus(null);}
      catch (error) {this.onStatus(error.message);}
    });
    this.initialize();
  }
  initialize() {
    const gl = this.gl;
    const compile = (type, source) => {
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
        const message = gl.getShaderInfoLog(shader);
        gl.deleteShader(shader);
        throw new Error(`Shader 编译失败：${message}`);
      }
      return shader;
    };
    const link = source => {
      const vertex = compile(gl.VERTEX_SHADER, vertexSource), fragment = compile(gl.FRAGMENT_SHADER, source);
      const program = gl.createProgram();
      gl.attachShader(program, vertex); gl.attachShader(program, fragment); gl.linkProgram(program);
      gl.deleteShader(vertex); gl.deleteShader(fragment);
      if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
        const message = gl.getProgramInfoLog(program);
        gl.deleteProgram(program);
        throw new Error(`Shader 链接失败：${message}`);
      }
      return program;
    };
    this.program = link(this.fragmentSource);
    this.copyProgram = link(copySource);
    this.copyUniform = gl.getUniformLocation(this.copyProgram, 'uImage');
    this.copyExposureUniform = gl.getUniformLocation(this.copyProgram, 'uExposure');
    this.uniforms = Object.fromEntries(['uResolution','uTime','uResponse','uBrightness','uReactive','uAudio','uSpectrum','uCharge','uArcPhase','uInspectGroup','uCamera','uHistory','uHistoryWeight']
      .map(name => [name, gl.getUniformLocation(this.program, name)]));
    this.vao = gl.createVertexArray();
    gl.bindVertexArray(this.vao);
    this.texture = gl.createTexture();
    gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, this.texture);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.R32F, 64, 3, 0, gl.RED, gl.FLOAT, new Float32Array(64 * 3));
    this.historyTargets = [];
    this.historyWidth = this.historyHeight = 0;
    this.historyIndex = 0;
    this.historyKey = null;
    this.clearHistory();
  }
  clearHistory() {this.historyValid = false;}
  resizeHistory(width, height) {
    if (this.historyWidth === width && this.historyHeight === height) return;
    const gl = this.gl;
    for (const target of this.historyTargets) {
      gl.deleteFramebuffer(target.framebuffer);
      gl.deleteTexture(target.texture);
    }
    this.historyTargets = Array.from({length: 2}, () => {
      const texture = gl.createTexture(), framebuffer = gl.createFramebuffer();
      gl.bindTexture(gl.TEXTURE_2D, texture);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, width, height, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
      gl.bindFramebuffer(gl.FRAMEBUFFER, framebuffer);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, texture, 0);
      if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE)
        throw new Error('无法创建流光拖尾缓冲，请降低画质后重试。');
      return {texture, framebuffer};
    });
    this.historyWidth = width; this.historyHeight = height;
    this.clearHistory();
  }
  render(time, response, settings, dt = 1 / 60) {
    if (this.lost) return;
    const gl = this.gl, canvas = this.canvas;
    let ratio = Math.min(devicePixelRatio || 1, 1.5) * settings.quality;
    ratio *= Math.min(1, Math.sqrt(2560 * 1440 / Math.max(1, innerWidth * innerHeight * ratio * ratio)));
    const width = Math.max(1, Math.round(innerWidth * ratio)), height = Math.max(1, Math.round(innerHeight * ratio));
    if (canvas.width !== width || canvas.height !== height) {canvas.width = width; canvas.height = height;}
    const trails = settings.reactive ? Math.max(0, Math.min(1, settings.trails ?? .65)) : 0;
    const composite = settings.reactive;
    const historyKey = JSON.stringify([response.frame.streamId, response.historyRevision, settings.reactive, settings.inspectGroup ?? 0, response.bindings]);
    if (this.historyKey !== historyKey) {this.clearHistory(); this.historyKey = historyKey;}
    if (composite) this.resizeHistory(width, height);
    if (trails === 0) this.clearHistory();
    const writeIndex = 1 - this.historyIndex;
    gl.bindFramebuffer(gl.FRAMEBUFFER, composite ? this.historyTargets[writeIndex].framebuffer : null);
    gl.viewport(0, 0, width, height);
    gl.useProgram(this.program); gl.bindVertexArray(this.vao);
    gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, this.texture);
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 64, 3, gl.RED, gl.FLOAT, response.electricTexture);
    gl.uniform2f(this.uniforms.uResolution, width, height);
    gl.uniform1f(this.uniforms.uTime, time);
    gl.uniform1f(this.uniforms.uResponse, settings.reactive ? settings.response : 0);
    gl.uniform1f(this.uniforms.uBrightness, settings.brightness);
    gl.uniform1i(this.uniforms.uReactive, settings.reactive ? 1 : 0);
    gl.uniform4fv(this.uniforms.uAudio, response.level);
    gl.uniform1i(this.uniforms.uSpectrum, 0);
    gl.uniform1f(this.uniforms.uCharge, response.charge);
    gl.uniform3fv(this.uniforms.uArcPhase, response.arcPhases);
    gl.uniform1i(this.uniforms.uInspectGroup, settings.inspectGroup ?? 0);
    const sway = settings.reactive ? (settings.camera ?? .65) * (.4 + .6 * response.level[0] * Math.min(settings.response, 1)) : 0;
    gl.uniform3f(this.uniforms.uCamera,
      sway * (.035 * Math.sin(time * .73) + .012 * Math.sin(time * 1.83)),
      sway * (.025 * Math.cos(time * .61) + .008 * Math.sin(time * 1.37)),
      sway * .025 * Math.sin(time * .47));
    gl.activeTexture(gl.TEXTURE1);
    gl.bindTexture(gl.TEXTURE_2D, this.historyTargets[this.historyIndex]?.texture ?? this.texture);
    gl.uniform1i(this.uniforms.uHistory, 1);
    gl.uniform1f(this.uniforms.uHistoryWeight, trails > 0 && this.historyValid ? Math.exp(-Math.max(0, dt) / (.06 + .24 * trails)) : 0);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    if (composite) {
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      gl.useProgram(this.copyProgram);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, this.historyTargets[writeIndex].texture);
      gl.uniform1i(this.copyUniform, 0);
      const pulsing = Math.max(0, Math.min(1, settings.pulsing ?? 1)) * Math.min(settings.response, 1);
      gl.uniform1f(this.copyExposureUniform, 1 + (response.exposure - 1) * pulsing);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      this.historyIndex = writeIndex;
      this.historyValid = trails > 0;
      gl.useProgram(this.program);
      gl.bindTexture(gl.TEXTURE_2D, this.texture);
    }
  }
}
