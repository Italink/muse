import {AudioSession} from './audio-session.mjs';
import {emptyFrame, VisualResponse, ARC_STEM_PRESETS} from './audio-frame.mjs';
import {ShaderRenderer} from './renderer.mjs';
import {NowPlayingView} from './now-playing.mjs';

const byId = id => document.getElementById(id);
const settings = {reactive: true, response: 1, speed: 1, brightness: 1, quality: .75, inspectGroup: 0, camera: .65, trails: .65, pulsing: 1};
const response = new VisualResponse(), nowPlaying = new NowPlayingView();
let latestFrame = emptyFrame(), playbackState = 'stopped', renderer, retryTimer, disposed = false;
let audioError = '', renderError = '';
const showNotice = () => {
  byId('notice').textContent = renderError || audioError;
  byId('notice').hidden = !byId('notice').textContent;
};
const retryConnection = () => {
  clearTimeout(retryTimer);
  if (!disposed) retryTimer = setTimeout(initializeNative, 4000);
};
const audio = new AudioSession({
  onFrame(frame) {
    latestFrame = frame;
    response.receive(frame, performance.now() / 1000);
    document.body.dataset.separationState = frame.separation.state;
    if (frame.backend === 'native-stems') {
      audioError = frame.separation.error ? `声部分离失败：${frame.separation.error}` : '';
      showNotice();
    }
  },
  onState(state) {
    playbackState = state.state;
    document.body.dataset.audioState = state.state;
    document.body.dataset.audioKind = state.kind ?? '';
    nowPlaying.setActive(['loading', 'playing'].includes(state.state));
    if (state.state === 'error') retryConnection();
  },
  onError(message) {audioError = message; showNotice();},
  onMedia: value => nowPlaying.receive(value),
});

async function initializeNative() {
  if (disposed || audio.session) return;
  try {
    const result = await fetch('/native/status');
    if (disposed) return;
    if (!result.ok) throw new Error('实时音频服务未连接');
    const status = await result.json();
    if (disposed) return;
    if (!status.available) throw new Error('实时音频服务未启动');
    if (status.autoStart === false) return;
    audioError = ''; showNotice();
    audio.start();
  } catch (error) {audioError = error.message; showNotice(); retryConnection();}
}

const panel = byId('effects-panel'), panelToggle = byId('settings-toggle');
function setPanelVisible(visible, persist = true) {
  if (!visible && panel.contains(document.activeElement)) panelToggle.focus();
  panel.hidden = !visible;
  panelToggle.setAttribute('aria-expanded', String(visible));
  const label = visible ? '隐藏效果设置' : '显示效果设置';
  panelToggle.setAttribute('aria-label', label); panelToggle.title = label;
  if (persist) try {localStorage.setItem('muse-effects-visible', String(visible));} catch {}
}
let panelVisible = !matchMedia('(max-width: 540px)').matches;
try {const saved = localStorage.getItem('muse-effects-visible'); if (saved !== null) panelVisible = saved === 'true';} catch {}
setPanelVisible(panelVisible, false);
panelToggle.onclick = () => setPanelVisible(panel.hidden);
document.addEventListener('keydown', event => {if (event.key === 'Escape' && !panel.hidden) setPanelVisible(false);});

byId('reactive').onchange = event => {
  if (event.target.checked) response.flowTime = time;
  else time = response.flowTime;
  settings.reactive = event.target.checked;
  for (const control of document.querySelectorAll('.arc-binding-select, #inspect-group, #camera, #trails, #pulsing')) control.disabled = !settings.reactive;
};
for (let group = 0; group < 3; ++group) {
  const select = byId(`arc-binding-${group}`);
  for (const preset of ARC_STEM_PRESETS) select.add(new Option(preset.label, preset.id));
  select.value = response.bindings[group];
  select.onchange = event => response.setArcBinding(group, event.target.value);
}
byId('inspect-group').onchange = event => {settings.inspectGroup = Number(event.target.value);};
for (const key of ['response', 'speed', 'brightness', 'quality', 'camera', 'trails', 'pulsing']) {
  byId(key).oninput = event => {
    settings[key] = Number(event.target.value);
    if (key !== 'quality') byId(`${key}-value`).textContent = key === 'speed' ? `${settings[key].toFixed(2)}×` : `${Math.round(settings[key] * 100)}%`;
  };
}

const spectrumCanvas = byId('spectrum'), spectrumContext = spectrumCanvas.getContext('2d');
let last = performance.now() / 1000, time = response.flowTime;
function draw(nowMs) {
  const now = nowMs / 1000, dt = Math.min(Math.max(now - last, 0), .1);
  last = now;
  response.update(dt, now, settings.reactive ? settings.speed * settings.response : 0);
  if (settings.reactive) time = response.flowTime;
  else time += dt * settings.speed;
  renderer?.render(time, response, settings, dt);
  nowPlaying.draw(now);
  if (!panel.hidden) for (let group = 0; group < 3; ++group)
    byId(`arc-activity-${group}`).style.width = `${Math.round(response.arcLevels[group] * 100)}%`;
  const ratio = Math.min(devicePixelRatio || 1, 2);
  const width = Math.max(1, Math.round(spectrumCanvas.clientWidth * ratio));
  const height = Math.max(1, Math.round(spectrumCanvas.clientHeight * ratio));
  if (spectrumCanvas.width !== width || spectrumCanvas.height !== height) {spectrumCanvas.width = width; spectrumCanvas.height = height;}
  const ctx = spectrumContext, bandWidth = width / response.heights.length;
  ctx.clearRect(0, 0, width, height);
  for (let i = 0; i < response.heights.length; ++i) {
    const level = Math.max(0, Math.min(1, response.heights[i])), barHeight = Math.max(ratio, level * (height - ratio));
    ctx.fillStyle = `rgba(207,240,185,${.12 + level * .7})`;
    ctx.fillRect(i * bandWidth + bandWidth * .14, height - barHeight, bandWidth * .72, barHeight);
  }
  requestAnimationFrame(draw);
}
try {
  const result = await fetch(new URL('./zippy-zaps.frag', import.meta.url));
  if (!result.ok) throw new Error('背景加载失败');
  renderer = new ShaderRenderer(byId('visual'), await result.text(), message => {renderError = message ?? ''; showNotice();});
  document.body.dataset.renderer = 'ready';
} catch (error) {document.body.dataset.renderer = 'error'; renderError = error.message; showNotice();}
requestAnimationFrame(draw);
initializeNative();
window.addEventListener('pagehide', () => {disposed = true; clearTimeout(retryTimer); audio.stop();});

// Read-only diagnostics for the local preview and effect checks.
window.spectrumVisualizer = Object.freeze({
  get frame() {return structuredClone(latestFrame);},
  get state() {return playbackState;},
  get light() {return {pulseCount: response.pulseCount, bindings: [...response.bindings],
    arcLevels: Array.from(response.arcLevels), arcPhases: Array.from(response.arcPhases),
    flowTime: response.flowTime, flowVelocity: response.flowVelocity, exposure: response.exposure};},
});
