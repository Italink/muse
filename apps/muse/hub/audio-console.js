(() => {
  const STEM_COLORS = {
    drums: { light: '#d97706', dark: '#f59e0b' },
    bass: { light: '#008ca5', dark: '#32c3d8' },
    other: { light: '#4f46e5', dark: '#818cf8' },
    vocals: { light: '#0d9488', dark: '#34d399' },
  };

  const BEAT_STATES = {
    waiting: '等待音频',
    acquiring: '积累节拍',
    tracking: '跟踪中',
    insufficient: '证据不足',
    silent: '静音',
  };

  const CONFIG_STATES = {
    preparing: '准备参数…',
    ready: '待生效',
    waiting: '',
    applied: '已生效',
    failed: '参数无效',
  };

  const STEM_STATES = {
    stopped: '未启用',
    idle: '空闲',
    loading: '加载模型…',
    warming: '预热中…',
    waiting: '等待音频',
    running: '运行中',
    silent: '静音',
    failed: '启动失败',
    closed: '已关闭',
  };

  function dotOpacity(intensity) {
    const x = [0.0, 0.3, 0.7, 1.0];
    const y = [0.0, 0.5, 0.9, 1.0];
    const m = [1.9524, 1.2651, 0.4884, 0.0476];
    const v = Math.max(0, Math.min(1, intensity));
    let k = 0;
    while (k < 2 && v > x[k + 1]) k += 1;
    const h = x[k + 1] - x[k];
    const t = (v - x[k]) / h;
    const t2 = t * t;
    const t3 = t2 * t;
    const val = (2 * t3 - 3 * t2 + 1) * y[k] + (t3 - 2 * t2 + t) * h * m[k]
      + (-2 * t3 + 3 * t2) * y[k + 1] + (t3 - t2) * h * m[k + 1];
    return Math.max(0, Math.min(1, val));
  }

  function formatClock(seconds) {
    if (!Number.isFinite(seconds) || seconds < 0) return '0:00';
    const whole = Math.floor(seconds);
    const mins = Math.floor(whole / 60);
    const secs = whole % 60;
    return `${mins}:${String(secs).padStart(2, '0')}`;
  }

  function formatHz(hz) {
    if (!Number.isFinite(hz) || hz <= 0) return '';
    if (hz >= 1000) {
      const k = hz / 1000;
      return (k >= 10 ? Math.round(k) : Number(k.toFixed(1))) + 'k';
    }
    return String(Math.round(hz));
  }

  function parseLrc(raw) {
    if (!raw || typeof raw !== 'string') return [];
    const lines = [];
    const tagRe = /\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g;
    for (const row of raw.split(/\r?\n/)) {
      const times = [];
      let match;
      tagRe.lastIndex = 0;
      while ((match = tagRe.exec(row)) !== null) {
        const mins = Number(match[1]);
        const secs = Number(match[2]);
        const fracStr = match[3] || '';
        const frac = fracStr ? Number(fracStr) / Math.pow(10, fracStr.length) : 0;
        times.push(mins * 60 + secs + frac);
      }
      if (!times.length) continue;
      const text = row.replace(tagRe, '').trim();
      if (!text) continue;
      for (const time of times) lines.push({ time, text });
    }
    lines.sort((a, b) => a.time - b.time);
    return lines;
  }

  function updateRangeProgress(input) {
    const min = Number(input.min);
    const max = Number(input.max);
    const val = Number(input.value);
    const pct = max > min ? ((val - min) / (max - min)) * 100 : 0;
    input.style.setProperty('--progress', Math.max(0, Math.min(100, pct)) + '%');
  }

  function initAudioConsole(bridge, callbacks = {}) {
    const root = document.querySelector('#audio-control');
    if (!root) return null;

    const sourceSelect = document.querySelector('#ac-source');
    const outputGroup = document.querySelector('#ac-output-group');
    const inputGroup = document.querySelector('#ac-input-group');
    const outputDeviceSelect = document.querySelector('#ac-output-device');
    const inputDeviceSelect = document.querySelector('#ac-input-device');
    const refreshDevicesBtn = document.querySelector('#ac-refresh-devices');
    const restartBtn = document.querySelector('#ac-restart');
    const restartLabel = document.querySelector('#ac-restart-label');
    const stopBtn = document.querySelector('#ac-stop');
    const fileBar = document.querySelector('#ac-file-bar');
    const pickFileBtn = document.querySelector('#ac-pick-file');
    const fileNameEl = document.querySelector('#ac-file-name');
    const fileToggleBtn = document.querySelector('#ac-file-toggle');
    const fileToggleIcon = document.querySelector('#ac-file-toggle-icon');
    const fileToggleLabel = document.querySelector('#ac-file-toggle-label');
    const fileClockEl = document.querySelector('#ac-file-clock');
    const fileBeginInput = document.querySelector('#ac-file-begin');
    const fileEndInput = document.querySelector('#ac-file-end');
    const fileAudibleInput = document.querySelector('#ac-file-audible');
    const fileLoopInput = document.querySelector('#ac-file-loop');
    const inputErrorEl = document.querySelector('#ac-input-error');

    const tabMixBtn = document.querySelector('#ac-tab-mix');
    const tabStemsBtn = document.querySelector('#ac-tab-stems');
    const monitorMetricsEl = document.querySelector('#ac-monitor-metrics');
    const mixPanel = document.querySelector('#ac-mix-panel');
    const stemsPanel = document.querySelector('#ac-stems-panel');
    const spectrumCanvas = document.querySelector('#ac-spectrum-canvas');
    const canvasEmptyEl = document.querySelector('#ac-canvas-empty');

    const energyBassBar = document.querySelector('#ac-energy-bass');
    const energyBassDb = document.querySelector('#ac-energy-bass-db');
    const energyMidBar = document.querySelector('#ac-energy-mid');
    const energyMidDb = document.querySelector('#ac-energy-mid-db');
    const energyTrebleBar = document.querySelector('#ac-energy-treble');
    const energyTrebleDb = document.querySelector('#ac-energy-treble-db');
    const dotOnset = document.querySelector('#ac-dot-onset');
    const dotAccent = document.querySelector('#ac-dot-accent');
    const dotBeat = document.querySelector('#ac-dot-beat');
    const countOnset = document.querySelector('#ac-count-onset');
    const countAccent = document.querySelector('#ac-count-accent');
    const countBeat = document.querySelector('#ac-count-beat');
    const beatBpmEl = document.querySelector('#ac-beat-bpm');
    const beatConfEl = document.querySelector('#ac-beat-conf');
    const beatConfBar = document.querySelector('#ac-beat-conf-bar');
    const beatPhaseDot = document.querySelector('#ac-beat-phase-dot');

    const stemsPerfSelect = document.querySelector('#ac-stems-perf');
    const stemsBackendSelect = document.querySelector('#ac-stems-backend');
    const stemsMetricsEl = document.querySelector('#ac-stems-metrics');
    const stemsNoticeEl = document.querySelector('#ac-stems-notice');
    const stemTiles = new Map();
    for (const tile of root.querySelectorAll('.audio-stem-tile')) {
      const id = tile.dataset.stemTrack;
      stemTiles.set(id, {
        tile,
        dot: tile.querySelector('[data-stem-dot]'),
        db: tile.querySelector('[data-stem-db]'),
        canvas: tile.querySelector('[data-stem-canvas]'),
        lastHeights: [],
      });
    }

    const smtcSessionSelect = document.querySelector('#ac-smtc-session');
    const smtcRetryBtn = document.querySelector('#ac-smtc-retry');
    const smtcCoverEl = document.querySelector('#ac-smtc-cover');
    const smtcTitleEl = document.querySelector('#ac-smtc-title');
    const smtcAppEl = document.querySelector('#ac-smtc-app');
    const smtcArtistEl = document.querySelector('#ac-smtc-artist');
    const smtcProgressFill = document.querySelector('#ac-smtc-progress-fill');
    const smtcClockEl = document.querySelector('#ac-smtc-clock');
    const lyricsLinesEl = document.querySelector('#ac-lyrics-lines');
    const lyricPrevEl = document.querySelector('#ac-lyric-prev');
    const lyricCurrEl = document.querySelector('#ac-lyric-curr');
    const lyricNextEl = document.querySelector('#ac-lyric-next');
    const lyricEmptyEl = document.querySelector('#ac-lyric-empty');

    const configStateEl = document.querySelector('#ac-config-state');
    const resetAnalysisBtn = document.querySelector('#ac-reset-analysis');
    const gainRange = document.querySelector('#ac-gain-range');
    const gainInput = document.querySelector('#ac-gain');
    const adaptInput = document.querySelector('#ac-adapt');
    const bandsInput = document.querySelector('#ac-bands');
    const bandPresetButtons = [...root.querySelectorAll('[data-band-preset]')];
    const lowFreqInput = document.querySelector('#ac-low-freq');
    const highFreqInput = document.querySelector('#ac-high-freq');
    const responseRange = document.querySelector('#ac-response-range');
    const responseInput = document.querySelector('#ac-response');
    const peakWidthRange = document.querySelector('#ac-peak-width-range');
    const peakWidthInput = document.querySelector('#ac-peak-width');
    const contrastRange = document.querySelector('#ac-contrast-range');
    const contrastInput = document.querySelector('#ac-contrast');
    const floorRange = document.querySelector('#ac-floor-range');
    const floorInput = document.querySelector('#ac-floor');
    const bodyMixRange = document.querySelector('#ac-body-mix-range');
    const bodyMixInput = document.querySelector('#ac-body-mix');

    const liveBadge = document.querySelector('#audio-live-badge');
    const liveBadgeText = document.querySelector('#audio-live-text');

    let visible = false;
    let activeSubTab = 'mix';
    let currentInput = {
      mode: 'output',
      outputDeviceId: '',
      inputDeviceId: '',
      filePath: '',
      fileBegin: 0,
      fileEnd: 0,
      fileAudible: true,
      fileLoop: true,
      error: '',
    };
    let currentAnalysis = {
      bandCount: 256,
      lowFrequency: 40,
      highFrequency: 12000,
      gainDb: 0,
      adapt: true,
      bandwidthOffset: 1,
      peakWidth: 1.5,
      contrast: 1.2,
      valleyFloor: 0.02,
      toneWeight: 0.85,
    };
    let currentStems = {
      compiled: false,
      available: false,
      running: false,
      performance: 'balanced',
      backend: 'directml',
      backends: { directml: false, cuda: false, cpu: false },
      status: '',
    };
    let lastDevices = { outputs: [], inputs: [] };
    let lastSpectrumFrame = { ready: false, heights: [], frequenciesHz: [] };
    let analysisTimer = 0;
    let pendingAnalysisPatch = {};

    let smtcState = {
      preferredSession: '',
      appId: '',
      appLabel: '',
      title: '',
      artist: '',
      album: '',
      cover: '',
      lyricsRaw: '',
      lyricsLines: [],
      lyricsResolved: false,
      position: 0,
      duration: 0,
      rate: 1,
      playing: false,
      syncedAt: 0,
      sessions: [],
    };
    let smtcRaf = 0;
    let lastCoverUrl = '';

    const sliderPairs = [
      { key: 'gainDb', range: gainRange, num: gainInput, scale: 1 },
      { key: 'bandwidthOffset', range: responseRange, num: responseInput, scale: 1 },
      { key: 'peakWidth', range: peakWidthRange, num: peakWidthInput, scale: 1 },
      { key: 'contrast', range: contrastRange, num: contrastInput, scale: 1 },
      { key: 'valleyFloor', range: floorRange, num: floorInput, scale: 100 },
      { key: 'toneWeight', range: bodyMixRange, num: bodyMixInput, scale: 100 },
    ];

    function isLight() {
      return document.documentElement.dataset.theme === 'light';
    }

    function sendInputPatch(patch) {
      currentInput = { ...currentInput, ...patch };
      updateSourceVisibility();
      bridge.postMessage({ type: 'audioInput', ...currentInput });
    }

    function queueAnalysisPatch(patch, immediate = false) {
      pendingAnalysisPatch = { ...pendingAnalysisPatch, ...patch };
      currentAnalysis = { ...currentAnalysis, ...patch };
      if (analysisTimer) {
        clearTimeout(analysisTimer);
        analysisTimer = 0;
      }
      const flush = () => {
        analysisTimer = 0;
        const values = pendingAnalysisPatch;
        pendingAnalysisPatch = {};
        if (Object.keys(values).length) {
          bridge.postMessage({ type: 'audioAnalysis', values });
        }
      };
      if (immediate) {
        flush();
      } else {
        const isLayoutParam = Object.prototype.hasOwnProperty.call(pendingAnalysisPatch, 'bandwidthOffset')
          || Object.prototype.hasOwnProperty.call(pendingAnalysisPatch, 'bandCount')
          || Object.prototype.hasOwnProperty.call(pendingAnalysisPatch, 'lowFrequency')
          || Object.prototype.hasOwnProperty.call(pendingAnalysisPatch, 'highFrequency');
        analysisTimer = setTimeout(flush, isLayoutParam ? 75 : 35);
      }
    }

    function updateSourceVisibility() {
      const mode = currentInput.mode;
      const showOutput = mode === 'output' || mode === 'mixed';
      const showInput = mode === 'microphone' || mode === 'mixed';
      const showFile = mode === 'file';
      outputGroup.hidden = !showOutput;
      inputGroup.hidden = !showInput;
      fileBar.hidden = !showFile;
      refreshDevicesBtn.hidden = !(showOutput || showInput);
      stopBtn.disabled = mode === 'stopped';
      restartLabel.textContent = mode === 'file' ? '重播' : mode === 'stopped' ? '启动' : '重连';
    }

    function populateDeviceSelect(select, devices, selectedId, defaultLabel) {
      if (document.activeElement === select) return;
      select.replaceChildren();
      const defOpt = document.createElement('option');
      defOpt.value = '';
      defOpt.textContent = defaultLabel;
      select.append(defOpt);
      let found = !selectedId;
      for (const dev of devices) {
        const opt = document.createElement('option');
        opt.value = dev.id;
        opt.textContent = dev.isDefault ? `${dev.name}（默认）` : dev.name;
        if (dev.id === selectedId) found = true;
        select.append(opt);
      }
      if (!found && selectedId) {
        const missing = document.createElement('option');
        missing.value = selectedId;
        missing.textContent = '已保存设备（未连接）';
        select.append(missing);
      }
      select.value = selectedId || '';
    }

    function syncAnalysisControls() {
      for (const pair of sliderPairs) {
        const displayVal = Number((currentAnalysis[pair.key] * pair.scale).toFixed(2));
        if (document.activeElement !== pair.range) {
          pair.range.value = String(displayVal);
          updateRangeProgress(pair.range);
        }
        if (document.activeElement !== pair.num) {
          pair.num.value = String(displayVal);
        }
      }
      if (document.activeElement !== adaptInput) adaptInput.checked = Boolean(currentAnalysis.adapt);
      if (document.activeElement !== bandsInput) bandsInput.value = String(currentAnalysis.bandCount);
      for (const btn of bandPresetButtons) {
        btn.setAttribute('aria-pressed', String(Number(btn.dataset.bandPreset) === Number(currentAnalysis.bandCount)));
      }
      if (document.activeElement !== lowFreqInput) lowFreqInput.value = String(Math.round(currentAnalysis.lowFrequency));
      if (document.activeElement !== highFreqInput) highFreqInput.value = String(Math.round(currentAnalysis.highFrequency));
    }

    function syncStemsControls() {
      const canEnable = Boolean(currentStems.compiled && currentStems.available);
      stemsPerfSelect.disabled = !canEnable;
      stemsPerfSelect.value = currentStems.performance || 'balanced';
      stemsBackendSelect.disabled = !canEnable;
      for (const opt of stemsBackendSelect.options) {
        const key = opt.value;
        opt.disabled = !currentStems.backends?.[key];
      }
      stemsBackendSelect.value = currentStems.backend || 'directml';

      let notice = '';
      let tone = 'info';
      if (!currentStems.compiled) {
        notice = '当前为混音构建，未包含声部分离模块。';
      } else if (!currentStems.available) {
        notice = currentStems.status || '缺少分轨模型文件（stems/），无法启用实时四轨分离。';
        tone = 'warning';
      } else if (currentStems.status) {
        notice = currentStems.status;
        tone = /失败|缺少|无法/.test(notice) ? 'error' : 'info';
      }
      stemsNoticeEl.textContent = notice;
      stemsNoticeEl.dataset.tone = tone;
      stemsNoticeEl.hidden = !notice;
      if (!canEnable) {
        stemsMetricsEl.textContent = '不可用';
      } else if (activeSubTab === 'stems' && !currentStems.running) {
        stemsMetricsEl.textContent = '正在启动…';
      }
    }

    function sizeCanvas(canvas) {
      const rect = canvas.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) return null;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.round(rect.width * dpr);
      const h = Math.round(rect.height * dpr);
      if (canvas.width !== w || canvas.height !== h) {
        canvas.width = w;
        canvas.height = h;
      }
      return { width: rect.width, height: rect.height, dpr };
    }

    function drawSpectrumCanvas(frame) {
      const metrics = sizeCanvas(spectrumCanvas);
      if (!metrics) return;
      const { width, height, dpr } = metrics;
      const ctx = spectrumCanvas.getContext('2d');
      if (!ctx) return;

      const light = isLight();
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.clearRect(0, 0, width, height);

      ctx.fillStyle = light ? '#f2f7fb' : '#0d1722';
      ctx.fillRect(0, 0, width, height);

      const heights = frame.ready && Array.isArray(frame.heights) ? frame.heights : [];
      const freqs = Array.isArray(frame.frequenciesHz) ? frame.frequenciesHz : [];
      const count = heights.length;
      const padX = 14;
      const padTop = 14;
      const axisH = 22;
      const dotRowH = count ? Math.max(14, Math.min(20, (width - padX * 2) / count * 0.7 + 10)) : 16;
      const plotW = Math.max(10, width - padX * 2);
      const plotH = Math.max(30, height - padTop - axisH - dotRowH);
      const plotBottom = padTop + plotH;

      ctx.strokeStyle = light ? 'rgba(148, 169, 191, 0.28)' : 'rgba(100, 145, 178, 0.16)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      for (let i = 0; i <= 4; i += 1) {
        const y = Math.round(padTop + (plotH * i) / 4) + 0.5;
        ctx.moveTo(padX, y);
        ctx.lineTo(padX + plotW, y);
      }
      ctx.stroke();

      canvasEmptyEl.hidden = count > 0;
      if (count > 0) {
        const step = plotW / count;
        const barW = step >= 1.5 ? Math.max(1, step * 0.72) : Math.max(0.5, step * 0.85);
        const barGrad = ctx.createLinearGradient(0, padTop, 0, plotBottom);
        if (light) {
          barGrad.addColorStop(0, '#00b4cc');
          barGrad.addColorStop(1, '#007d94');
        } else {
          barGrad.addColorStop(0, '#6ee7d8');
          barGrad.addColorStop(0.55, '#32c3d8');
          barGrad.addColorStop(1, '#12819b');
        }
        ctx.fillStyle = barGrad;
        for (let i = 0; i < count; i += 1) {
          const val = Math.max(0, Math.min(1, heights[i] || 0));
          const bh = val * plotH;
          if (bh < 0.5) continue;
          const x = padX + step * i + (step - barW) * 0.5;
          ctx.fillRect(x, plotBottom - bh, barW, bh);
        }

        const dotY = plotBottom + dotRowH * 0.52;
        const radius = Math.max(1.1, Math.min(3.2, step * 0.32));
        const dotRgb = light ? '0, 140, 165' : '112, 220, 196';
        for (let i = 0; i < count; i += 1) {
          const alpha = dotOpacity(heights[i] || 0);
          if (alpha < 0.02) continue;
          ctx.fillStyle = `rgba(${dotRgb}, ${alpha.toFixed(3)})`;
          ctx.beginPath();
          ctx.arc(padX + step * (i + 0.5), dotY, radius, 0, Math.PI * 2);
          ctx.fill();
        }

        if (freqs.length === count) {
          ctx.fillStyle = light ? '#5c6f84' : '#7f98b0';
          ctx.font = '11px "Segoe UI", "Microsoft YaHei UI", sans-serif';
          ctx.textBaseline = 'top';
          ctx.textAlign = 'center';
          const tickStride = Math.max(1, Math.floor(count / 8));
          let lastRight = -Infinity;
          for (let i = 0; i < count; i += tickStride) {
            const label = formatHz(freqs[i]);
            if (!label) continue;
            const cx = Math.max(padX + 14, Math.min(padX + plotW - 14, padX + (i + 0.5) * step));
            if (cx - 18 < lastRight) continue;
            ctx.fillText(label, cx, plotBottom + dotRowH + 4);
            lastRight = cx + 18;
          }
        }
      }
      ctx.restore();
    }

    function drawStemTrackCanvas(id, heights) {
      const entry = stemTiles.get(id);
      if (!entry) return;
      entry.lastHeights = heights || [];
      const metrics = sizeCanvas(entry.canvas);
      if (!metrics) return;
      const { width, height, dpr } = metrics;
      const ctx = entry.canvas.getContext('2d');
      if (!ctx) return;

      const light = isLight();
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = light ? '#f2f7fb' : '#0d1722';
      ctx.fillRect(0, 0, width, height);

      const list = entry.lastHeights;
      const count = list.length;
      if (count > 0) {
        const padX = 8;
        const padY = 8;
        const plotW = Math.max(8, width - padX * 2);
        const plotH = Math.max(10, height - padY * 2);
        const step = plotW / count;
        const barW = step >= 1.5 ? Math.max(1, step * 0.72) : Math.max(0.5, step * 0.85);
        const palette = STEM_COLORS[id] || STEM_COLORS.bass;
        ctx.fillStyle = light ? palette.light : palette.dark;
        for (let i = 0; i < count; i += 1) {
          const v = Math.max(0, Math.min(1, list[i] || 0));
          const bh = v * plotH;
          if (bh < 0.5) continue;
          ctx.fillRect(padX + i * step + (step - barW) * 0.5, padY + plotH - bh, barW, bh);
        }
      }
      ctx.restore();
    }

    function applyEnergy(bar, label, db) {
      const safe = Number.isFinite(db) ? db : -120;
      const pct = Math.max(0, Math.min(100, ((safe + 72) / 72) * 100));
      bar.style.width = pct.toFixed(1) + '%';
      label.textContent = safe <= -115 ? '-\u221e dB' : `${safe.toFixed(1)} dB`;
    }

    function applyPulse(dot, flash) {
      const v = Math.max(0, Math.min(1, Number(flash) || 0));
      dot.style.opacity = (0.28 + v * 0.72).toFixed(2);
      dot.style.transform = `scale(${(1 + v * 0.25).toFixed(2)})`;
      dot.classList.toggle('is-lit', v > 0.15);
    }

    function renderSmtcTimeline() {
      const now = performance.now();
      let pos = smtcState.position;
      if (smtcState.playing && smtcState.syncedAt > 0) {
        pos += ((now - smtcState.syncedAt) / 1000) * (smtcState.rate || 1);
      }
      const dur = smtcState.duration > 0 ? smtcState.duration : 0;
      if (dur > 0) pos = Math.max(0, Math.min(dur, pos));
      else pos = Math.max(0, pos);

      const pct = dur > 0 ? (pos / dur) * 100 : 0;
      smtcProgressFill.style.width = pct.toFixed(2) + '%';
      smtcClockEl.textContent = `${formatClock(pos)} / ${formatClock(dur)}`;

      const lines = smtcState.lyricsLines;
      if (lines.length && smtcState.title) {
        let idx = -1;
        for (let i = 0; i < lines.length; i += 1) {
          if (lines[i].time <= pos + 0.08) idx = i;
          else break;
        }
        lyricsLinesEl.hidden = false;
        lyricEmptyEl.hidden = true;
        lyricPrevEl.textContent = idx > 0 ? lines[idx - 1].text : '';
        lyricCurrEl.textContent = idx >= 0 ? lines[idx].text : lines[0].text;
        lyricNextEl.textContent = idx >= 0 && idx + 1 < lines.length ? lines[idx + 1].text : (idx < 0 && lines.length > 1 ? lines[1].text : '');
        lyricCurrEl.classList.toggle('is-waiting', idx < 0);
      } else {
        lyricsLinesEl.hidden = true;
        lyricEmptyEl.hidden = false;
        if (!smtcState.title) lyricEmptyEl.textContent = smtcState.preferredSession ? '等待所选播放器' : '等待曲目';
        else if (!smtcState.lyricsResolved) lyricEmptyEl.textContent = '正在匹配同步歌词…';
        else lyricEmptyEl.textContent = '暂未匹配到同步歌词';
      }
    }

    function ensureSmtcLoop() {
      if (smtcRaf) return;
      if (!visible || !smtcState.playing) return;
      const step = () => {
        smtcRaf = 0;
        if (!visible || !smtcState.playing) return;
        renderSmtcTimeline();
        smtcRaf = requestAnimationFrame(step);
      };
      smtcRaf = requestAnimationFrame(step);
    }

    function stopSmtcLoop() {
      if (smtcRaf) {
        cancelAnimationFrame(smtcRaf);
        smtcRaf = 0;
      }
    }

    function populateSmtcSessions() {
      if (document.activeElement === smtcSessionSelect) return;
      smtcSessionSelect.replaceChildren();
      const autoOpt = document.createElement('option');
      autoOpt.value = '';
      autoOpt.textContent = '自动 · 跟随当前播放';
      smtcSessionSelect.append(autoOpt);

      let foundPreferred = !smtcState.preferredSession;
      for (const item of smtcState.sessions) {
        const opt = document.createElement('option');
        opt.value = item.id;
        const prefix = item.playing ? '▶ ' : '';
        opt.textContent = `${prefix}${item.label || item.id}`;
        if (item.id === smtcState.preferredSession) foundPreferred = true;
        smtcSessionSelect.append(opt);
      }
      if (!foundPreferred && smtcState.preferredSession) {
        const pinned = document.createElement('option');
        pinned.value = smtcState.preferredSession;
        pinned.textContent = `${smtcState.preferredSession}（离线）`;
        smtcSessionSelect.append(pinned);
      }
      smtcSessionSelect.value = smtcState.preferredSession || '';
    }

    function clearStemTiles() {
      for (const entry of stemTiles.values()) {
        entry.canvas.width = 0;
        entry.canvas.height = 0;
        entry.lastHeights = [];
        entry.db.textContent = '-\u221e dB';
        applyPulse(entry.dot, 0);
      }
    }

    function setSubTab(tab) {
      activeSubTab = tab === 'stems' ? 'stems' : 'mix';
      const isStems = activeSubTab === 'stems';
      tabMixBtn.setAttribute('aria-selected', String(!isStems));
      tabMixBtn.setAttribute('aria-pressed', String(!isStems));
      tabStemsBtn.setAttribute('aria-selected', String(isStems));
      tabStemsBtn.setAttribute('aria-pressed', String(isStems));
      mixPanel.hidden = isStems;
      stemsPanel.hidden = !isStems;
      if (!isStems) {
        clearStemTiles();
      } else if (currentStems.compiled && currentStems.available) {
        stemsMetricsEl.textContent = '正在启动…';
      }
      bridge.postMessage({ type: 'audioConsoleView', stemsTab: isStems });
      requestAnimationFrame(() => {
        if (isStems) {
          for (const [id, entry] of stemTiles.entries()) drawStemTrackCanvas(id, entry.lastHeights);
        } else {
          drawSpectrumCanvas(lastSpectrumFrame);
        }
      });
    }

    sourceSelect.addEventListener('change', () => {
      const mode = sourceSelect.value;
      if (mode === 'file' && !currentInput.filePath) {
        currentInput.mode = 'file';
        updateSourceVisibility();
        bridge.postMessage({ type: 'pickAudioFile' });
        return;
      }
      sendInputPatch({ mode });
    });
    outputDeviceSelect.addEventListener('change', () => sendInputPatch({ outputDeviceId: outputDeviceSelect.value }));
    inputDeviceSelect.addEventListener('change', () => sendInputPatch({ inputDeviceId: inputDeviceSelect.value }));
    refreshDevicesBtn.addEventListener('click', () => bridge.postMessage({ type: 'audioDevicesRefresh' }));
    restartBtn.addEventListener('click', () => bridge.postMessage({ type: 'audioRestart' }));
    stopBtn.addEventListener('click', () => bridge.postMessage({ type: 'audioStop' }));
    pickFileBtn.addEventListener('click', () => bridge.postMessage({ type: 'pickAudioFile' }));
    fileToggleBtn.addEventListener('click', () => bridge.postMessage({ type: 'audioTogglePause' }));
    for (const input of [fileBeginInput, fileEndInput]) {
      input.addEventListener('change', () => {
        sendInputPatch({
          fileBegin: Math.max(0, Number(fileBeginInput.value) || 0),
          fileEnd: Math.max(0, Number(fileEndInput.value) || 0),
        });
      });
    }
    fileAudibleInput.addEventListener('change', () => sendInputPatch({ fileAudible: fileAudibleInput.checked }));
    fileLoopInput.addEventListener('change', () => sendInputPatch({ fileLoop: fileLoopInput.checked }));

    tabMixBtn.addEventListener('click', () => setSubTab('mix'));
    tabStemsBtn.addEventListener('click', () => setSubTab('stems'));

    const sendStemsUpdate = () => {
      bridge.postMessage({
        type: 'audioStems',
        performance: stemsPerfSelect.value,
        backend: stemsBackendSelect.value,
      });
    };
    stemsPerfSelect.addEventListener('change', sendStemsUpdate);
    stemsBackendSelect.addEventListener('change', sendStemsUpdate);

    smtcSessionSelect.addEventListener('change', () => {
      smtcState.preferredSession = smtcSessionSelect.value;
      bridge.postMessage({ type: 'audioMediaSession', appId: smtcState.preferredSession });
    });
    smtcRetryBtn.addEventListener('click', () => {
      smtcRetryBtn.disabled = true;
      bridge.postMessage({ type: 'audioRetryLyrics' });
      setTimeout(() => { smtcRetryBtn.disabled = !smtcState.title; }, 1200);
    });

    for (const pair of sliderPairs) {
      updateRangeProgress(pair.range);
      pair.range.addEventListener('input', () => {
        updateRangeProgress(pair.range);
        pair.num.value = pair.range.value;
        queueAnalysisPatch({ [pair.key]: Number(pair.range.value) / pair.scale }, false);
      });
      pair.range.addEventListener('change', () => {
        updateRangeProgress(pair.range);
        queueAnalysisPatch({ [pair.key]: Number(pair.range.value) / pair.scale }, true);
      });
      pair.num.addEventListener('change', () => {
        const min = Number(pair.range.min);
        const max = Number(pair.range.max);
        const parsed = Number(pair.num.value);
        const clamped = Number.isFinite(parsed) ? Math.max(min, Math.min(max, parsed)) : Number(pair.range.value);
        pair.num.value = String(clamped);
        pair.range.value = String(clamped);
        updateRangeProgress(pair.range);
        queueAnalysisPatch({ [pair.key]: clamped / pair.scale }, true);
      });
    }
    adaptInput.addEventListener('change', () => queueAnalysisPatch({ adapt: adaptInput.checked }, true));
    bandsInput.addEventListener('change', () => {
      const parsed = Math.round(Number(bandsInput.value) || 256);
      const clamped = Math.max(16, Math.min(2048, parsed));
      bandsInput.value = String(clamped);
      for (const btn of bandPresetButtons) {
        btn.setAttribute('aria-pressed', String(Number(btn.dataset.bandPreset) === clamped));
      }
      queueAnalysisPatch({ bandCount: clamped }, true);
    });
    for (const btn of bandPresetButtons) {
      btn.addEventListener('click', () => {
        const value = Number(btn.dataset.bandPreset);
        bandsInput.value = String(value);
        for (const item of bandPresetButtons) {
          item.setAttribute('aria-pressed', String(item === btn));
        }
        queueAnalysisPatch({ bandCount: value }, true);
      });
    }
    const commitFreqRange = () => {
      let lo = Math.max(1, Math.min(95000, Number(lowFreqInput.value) || 40));
      let hi = Math.max(2, Math.min(96000, Number(highFreqInput.value) || 12000));
      if (hi <= lo + 1) hi = Math.min(96000, lo + 10);
      lowFreqInput.value = String(Math.round(lo));
      highFreqInput.value = String(Math.round(hi));
      queueAnalysisPatch({ lowFrequency: lo, highFrequency: hi }, true);
    };
    lowFreqInput.addEventListener('change', commitFreqRange);
    highFreqInput.addEventListener('change', commitFreqRange);
    resetAnalysisBtn.addEventListener('click', () => {
      bridge.postMessage({ type: 'resetAudioAnalysis' });
      callbacks.onToast?.('已恢复默认分析参数');
    });

    if (typeof ResizeObserver !== 'undefined') {
      const ro = new ResizeObserver(() => {
        if (!visible) return;
        if (activeSubTab === 'stems') {
          for (const [id, entry] of stemTiles.entries()) drawStemTrackCanvas(id, entry.lastHeights);
        } else {
          drawSpectrumCanvas(lastSpectrumFrame);
        }
      });
      ro.observe(spectrumCanvas.parentElement);
      for (const entry of stemTiles.values()) ro.observe(entry.canvas);
    }

    function releaseCanvases() {
      spectrumCanvas.width = 0;
      spectrumCanvas.height = 0;
      lastSpectrumFrame = { ready: false, heights: [], frequenciesHz: [] };
      canvasEmptyEl.hidden = false;
      for (const entry of stemTiles.values()) {
        entry.canvas.width = 0;
        entry.canvas.height = 0;
        entry.lastHeights = [];
      }
    }

    return {
      setVisible(isVisible) {
        visible = Boolean(isVisible);
        if (liveBadge) liveBadge.hidden = !visible;
        if (visible) {
          requestAnimationFrame(() => {
            if (activeSubTab === 'stems') {
              for (const [id, entry] of stemTiles.entries()) drawStemTrackCanvas(id, entry.lastHeights);
            } else {
              drawSpectrumCanvas(lastSpectrumFrame);
            }
          });
          renderSmtcTimeline();
          ensureSmtcLoop();
        } else {
          stopSmtcLoop();
          if (analysisTimer) {
            clearTimeout(analysisTimer);
            analysisTimer = 0;
            const values = pendingAnalysisPatch;
            pendingAnalysisPatch = {};
            if (Object.keys(values).length) {
              bridge.postMessage({ type: 'audioAnalysis', values });
            }
          }
          releaseCanvases();
        }
      },

      redraw() {
        if (!visible) return;
        if (activeSubTab === 'stems') {
          for (const [id, entry] of stemTiles.entries()) drawStemTrackCanvas(id, entry.lastHeights);
        } else {
          drawSpectrumCanvas(lastSpectrumFrame);
        }
      },

      handleState(data) {
        if (data.input) {
          currentInput = { ...currentInput, ...data.input };
          if (document.activeElement !== sourceSelect) sourceSelect.value = currentInput.mode || 'output';
          populateDeviceSelect(outputDeviceSelect, lastDevices.outputs, currentInput.outputDeviceId, '跟随系统默认');
          populateDeviceSelect(inputDeviceSelect, lastDevices.inputs, currentInput.inputDeviceId, '跟随系统默认输入');
          const path = currentInput.filePath || '';
          const parts = path.split(/[\\/]/);
          fileNameEl.textContent = path ? parts[parts.length - 1] : '未选择文件';
          fileNameEl.title = path;
          if (document.activeElement !== fileBeginInput) fileBeginInput.value = String(currentInput.fileBegin || 0);
          if (document.activeElement !== fileEndInput) fileEndInput.value = String(currentInput.fileEnd || 0);
          fileAudibleInput.checked = currentInput.fileAudible !== false;
          fileLoopInput.checked = currentInput.fileLoop !== false;
          fileToggleBtn.disabled = currentInput.mode !== 'file' || !path;
          inputErrorEl.textContent = currentInput.error || '';
          inputErrorEl.hidden = !currentInput.error;
          updateSourceVisibility();
        }
        if (data.analysis) {
          currentAnalysis = { ...currentAnalysis, ...data.analysis };
          syncAnalysisControls();
        }
        if (data.stems) {
          currentStems = { ...currentStems, ...data.stems };
          syncStemsControls();
        }
      },

      handleDevices(data) {
        lastDevices = {
          outputs: Array.isArray(data.outputs) ? data.outputs : [],
          inputs: Array.isArray(data.inputs) ? data.inputs : [],
        };
        populateDeviceSelect(outputDeviceSelect, lastDevices.outputs, currentInput.outputDeviceId, '跟随系统默认');
        populateDeviceSelect(inputDeviceSelect, lastDevices.inputs, currentInput.inputDeviceId, '跟随系统默认输入');
      },

      handleFrame(data) {
        const input = data.input || {};
        const spec = data.spectrum || {};
        const rhythm = data.rhythm || {};
        const cfg = data.config || {};

        if (liveBadge && liveBadgeText) {
          const state = input.state || 'waiting';
          const sr = input.sampleRate ? `${(input.sampleRate / 1000).toFixed(input.sampleRate % 1000 ? 1 : 0)} kHz` : '';
          if (input.error) {
            liveBadge.dataset.tone = 'error';
            liveBadgeText.textContent = '采集异常';
          } else if (state === 'stopped') {
            liveBadge.dataset.tone = 'warning';
            liveBadgeText.textContent = '已停止';
          } else if (state === 'paused') {
            liveBadge.dataset.tone = 'warning';
            liveBadgeText.textContent = sr ? `已暂停 · ${sr}` : '已暂停';
          } else if (state === 'running') {
            liveBadge.dataset.tone = 'ok';
            const parts = ['运行中'];
            if (sr) parts.push(sr);
            if (spec.ready && Number.isFinite(spec.processingMs)) parts.push(`${spec.processingMs.toFixed(1)} ms`);
            liveBadgeText.textContent = parts.join(' · ');
          } else {
            liveBadge.dataset.tone = 'info';
            liveBadgeText.textContent = '等待音频';
          }
        }

        if (input.error) {
          inputErrorEl.textContent = input.error;
          inputErrorEl.hidden = false;
        } else if (!currentInput.error) {
          inputErrorEl.hidden = true;
        }

        if (input.playback) {
          const pb = input.playback;
          fileToggleBtn.disabled = false;
          fileToggleLabel.textContent = pb.ended ? '重播' : pb.paused ? '播放' : '暂停';
          fileToggleIcon.setAttribute('href', pb.paused || pb.ended ? '#icon-play' : '#icon-pause');
          fileClockEl.textContent = `${formatClock(pb.position)} / ${formatClock(pb.duration)}`;
        } else if (currentInput.mode === 'file') {
          fileClockEl.textContent = '0:00 / 0:00';
        }

        if (spec.ready) {
          const gainSign = spec.autoGainDb >= 0 ? '+' : '';
          monitorMetricsEl.textContent = `${spec.bandCount || 0} 柱 · 自动增益 ${gainSign}${Number(spec.autoGainDb || 0).toFixed(1)} dB · 窗 ${Number(spec.shortestWindowMs || 0).toFixed(0)}–${Number(spec.longestWindowMs || 0).toFixed(0)} ms`;
        } else {
          monitorMetricsEl.textContent = input.state === 'stopped' ? '已停止' : '等待音频输入';
        }

        lastSpectrumFrame = spec;
        if (visible && activeSubTab === 'mix') {
          drawSpectrumCanvas(spec);
        }

        applyEnergy(energyBassBar, energyBassDb, rhythm.bassDb);
        applyEnergy(energyMidBar, energyMidDb, rhythm.midDb);
        applyEnergy(energyTrebleBar, energyTrebleDb, rhythm.trebleDb);
        applyPulse(dotOnset, rhythm.onsetFlash);
        applyPulse(dotAccent, rhythm.accentFlash);
        applyPulse(dotBeat, rhythm.beatFlash);
        countOnset.textContent = String(rhythm.onsetCount || 0);
        countAccent.textContent = String(rhythm.accentCount || 0);
        countBeat.textContent = String(rhythm.beatCount || 0);

        const confPct = Math.round(Math.max(0, Math.min(1, Number(rhythm.confidence) || 0)) * 100);
        beatBpmEl.textContent = typeof rhythm.bpm === 'number'
          ? `${rhythm.bpm.toFixed(1)} BPM`
          : (BEAT_STATES[rhythm.beatState] || '等待音频');
        beatConfEl.textContent = `${confPct}%`;
        beatConfBar.style.width = `${confPct}%`;
        if (typeof rhythm.phase === 'number') {
          beatPhaseDot.hidden = false;
          beatPhaseDot.style.left = `${(Math.max(0, Math.min(1, rhythm.phase)) * 100).toFixed(1)}%`;
        } else {
          beatPhaseDot.hidden = true;
        }

        configStateEl.textContent = cfg.error ? '配置错误' : (CONFIG_STATES[cfg.state] || '');
        configStateEl.title = cfg.error || '';

        if (data.stems) {
          const st = data.stems;
          const canRun = Boolean(currentStems.compiled && currentStems.available);
          if (canRun) {
            const parts = [STEM_STATES[st.state] || st.state || '准备中'];
            if (st.provider) parts.push(st.provider);
            if (st.ready && Number.isFinite(st.inferenceMs)) parts.push(`推理 ${st.inferenceMs.toFixed(1)} ms`);
            stemsMetricsEl.textContent = parts.join(' · ');
          }
          if (st.error) {
            stemsNoticeEl.textContent = st.error;
            stemsNoticeEl.dataset.tone = 'error';
            stemsNoticeEl.hidden = false;
          } else if (canRun && !currentStems.status) {
            stemsNoticeEl.hidden = true;
          }
          if (Array.isArray(st.tracks)) {
            const keepDuringRebuild = Boolean(st.ready && st.state === 'running');
            for (const track of st.tracks) {
              const entry = stemTiles.get(track.id);
              if (!entry) continue;
              const safeDb = Number.isFinite(track.rmsDb) ? track.rmsDb : -120;
              entry.db.textContent = safeDb <= -115 ? '-\u221e dB' : `${safeDb.toFixed(1)} dB`;
              applyPulse(entry.dot, track.onsetFlash);
              const nextHeights = track.ready
                ? track.heights
                : (keepDuringRebuild && entry.lastHeights.length ? entry.lastHeights : []);
              if (visible && activeSubTab === 'stems') {
                drawStemTrackCanvas(track.id, nextHeights);
              } else {
                entry.lastHeights = nextHeights;
              }
            }
          }
        }
      },

      handleMedia(data) {
        smtcState.preferredSession = data.preferredSession || '';
        smtcState.appId = data.appId || '';
        smtcState.appLabel = data.appLabel || '';
        smtcState.title = data.title || '';
        smtcState.artist = data.artist || '';
        smtcState.album = data.album || '';
        smtcState.lyricsResolved = Boolean(data.lyricsResolved);
        smtcState.position = Number(data.position) || 0;
        smtcState.duration = Number(data.duration) || 0;
        smtcState.rate = Number(data.rate) || 1;
        smtcState.playing = Boolean(data.playing);
        smtcState.syncedAt = performance.now();
        smtcState.sessions = Array.isArray(data.sessions) ? data.sessions : [];

        if (Object.prototype.hasOwnProperty.call(data, 'cover')) {
          smtcState.cover = data.cover || '';
        }
        if (Object.prototype.hasOwnProperty.call(data, 'lyrics')) {
          smtcState.lyricsRaw = data.lyrics || '';
          smtcState.lyricsLines = parseLrc(smtcState.lyricsRaw);
        }

        populateSmtcSessions();

        smtcTitleEl.textContent = smtcState.title || '等待播放器';
        smtcTitleEl.title = smtcState.title || '';
        const artistParts = [smtcState.artist, smtcState.album].filter(Boolean);
        smtcArtistEl.textContent = smtcState.title
          ? (artistParts.join(' · ') || '未知艺人')
          : (smtcState.preferredSession ? '所选播放器未在播放' : '未检测到媒体会话');

        if (smtcState.appLabel) {
          smtcAppEl.textContent = smtcState.playing ? `${smtcState.appLabel} · 播放中` : `${smtcState.appLabel} · 已暂停`;
          smtcAppEl.dataset.tone = smtcState.playing ? 'ok' : 'info';
          smtcAppEl.hidden = false;
        } else {
          smtcAppEl.hidden = true;
        }

        if (smtcState.cover !== lastCoverUrl) {
          lastCoverUrl = smtcState.cover;
          if (smtcState.cover) {
            const img = document.createElement('img');
            img.src = smtcState.cover;
            img.alt = '';
            smtcCoverEl.replaceChildren(img);
          } else {
            const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
            svg.setAttribute('class', 'icon');
            svg.setAttribute('aria-hidden', 'true');
            const use = document.createElementNS('http://www.w3.org/2000/svg', 'use');
            use.setAttribute('href', '#icon-music');
            svg.append(use);
            smtcCoverEl.replaceChildren(svg);
          }
        }

        smtcRetryBtn.disabled = !smtcState.title;
        renderSmtcTimeline();
        if (visible && smtcState.playing) ensureSmtcLoop();
        else stopSmtcLoop();
      },
    };
  }

  window.museAudioConsoleInit = initAudioConsole;
})();
