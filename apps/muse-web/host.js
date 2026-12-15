(() => {
  'use strict';

  const DEMO_TRACK = {
    title: 'Sea Breeze',
    artist: 'Roa',
    album: 'CC BY 3.0',
    cover: '',
    lyrics: ''
  };

  const DESKTOP_ONLY_KEYS = new Set(['audioSource', 'stemPerformance']);
  const STORAGE_PREFIX = 'muse-web:v5:settings:';
  const THEME_STORAGE_KEY = 'muse-web:theme';
  const DRAWER_WIDTH_KEY = 'muse-web:drawer-width';
  const PROXY_STORAGE_KEY = 'muse-web:lyrics-proxy';

  function planSettingsTree(settings) {
    if (window.museSettingsTree?.plan) return window.museSettingsTree.plan(settings);
    const nodes = new Map(settings.map(setting => [setting.key, {setting, children: [], parent: null}]));
    const depths = new Map();
    const deps = key => {
      const s = nodes.get(key)?.setting;
      if (!s) return [];
      return [...new Set([s.parent, ...Object.keys(s.visibleWhen || {})])].filter(p => p && p !== key && nodes.has(p));
    };
    function depth(key, seen = new Set()) {
      if (depths.has(key)) return depths.get(key);
      if (seen.has(key)) return 0;
      const trail = new Set(seen).add(key);
      const res = 1 + Math.max(0, ...deps(key).map(p => depth(p, trail)));
      depths.set(key, res);
      return res;
    }
    for (const [key, node] of nodes) {
      if (nodes.has(node.setting.parent) && node.setting.parent !== key) node.parent = node.setting.parent;
      else {
        const parents = Object.keys(node.setting.visibleWhen || {}).filter(p => nodes.has(p) && p !== key);
        parents.sort((a, b) => depth(a) - depth(b));
        node.parent = parents.at(-1) || null;
      }
    }
    const roots = [];
    for (const node of nodes.values()) {
      if (node.parent && nodes.has(node.parent)) nodes.get(node.parent).children.push(node);
      else roots.push(node);
    }
    return {roots, nodes};
  }

  function isVisibleWhen(setting, values) {
    const cond = setting.visibleWhen;
    if (!cond || typeof cond !== 'object') return true;
    for (const [key, expected] of Object.entries(cond)) {
      const actual = values[key];
      if (Array.isArray(expected)) {
        if (!expected.includes(actual)) return false;
      } else if (actual !== expected) {
        return false;
      }
    }
    return true;
  }

  function formatTime(sec) {
    if (!Number.isFinite(sec) || sec < 0) return '0:00';
    const whole = Math.floor(sec);
    const m = Math.floor(whole / 60);
    const s = whole % 60;
    return `${m}:${String(s).padStart(2, '0')}`;
  }

  function stripFilenameSuffix(raw) {
    return String(raw || '')
      .replace(/(?:[_\-\s]+(?:[lrh]|hq|sq|flac|mp3|wav|320k|128k|24bit|ver\d*|v\d+))+$/gi, '')
      .replace(/[_\s]+$/g, '')
      .trim();
  }

  function cleanTrackTitle(raw) {
    return stripFilenameSuffix(
      String(raw || '').replace(/[\(\[（【][^\)\]）】]*[\)\]）】]/g, ' ')
    )
      .replace(/(?:[_\-\s]+(?:bootleg|remix|dj|mix|live))+$/gi, '')
      .replace(/\s{2,}/g, ' ')
      .trim();
  }

  function artistMatches(candidateArtist, targetArtist) {
    const a = String(candidateArtist || '').toLowerCase().replace(/\s+/g, '');
    const t = String(targetArtist || '').toLowerCase().replace(/\s+/g, '');
    if (!a || !t) return false;
    return a === t || a.includes(t) || t.includes(a);
  }

  function isReliableAutoMatch(item, cleanedTitle, cleanedArtist, durationSec) {
    const hasDur = durationSec > 0 && Number.isFinite(item.duration) && item.duration > 0;
    const durDiff = hasDur ? Math.abs(item.duration - durationSec) : Infinity;
    const t = String(item.trackName || '').toLowerCase().trim();
    const targetT = cleanedTitle.toLowerCase().trim();
    const titleExact = t === targetT || t.startsWith(targetT);
    if (cleanedArtist) {
      return artistMatches(item.artistName, cleanedArtist) && (!hasDur || durDiff <= 8);
    }
    return titleExact && hasDur && durDiff <= 5;
  }

  function scoreLyricCandidate(item, cleanedTitle, artist, durationSec) {
    let score = 0;
    const t = String(item.trackName || '').toLowerCase();
    const a = String(item.artistName || '').toLowerCase();
    const targetT = cleanedTitle.toLowerCase();
    const targetA = artist.toLowerCase();
    if (t === targetT) score += 50;
    else if (t.includes(targetT) || targetT.includes(t)) score += 25;
    if (targetA) {
      if (a === targetA) score += 45;
      else if (a.includes(targetA) || targetA.includes(a)) score += 25;
    }
    if (durationSec > 0 && Number.isFinite(item.duration) && item.duration > 0) {
      const diff = Math.abs(item.duration - durationSec);
      score += Math.max(0, 35 - diff * 0.6);
    }
    return score;
  }

  async function resolveAssetRoots() {
    const candidates = ['./wallpapers/', '../../wallpapers/'];
    for (const base of candidates) {
      try {
        const res = await fetch(`${base}aurora-night/wallpaper.json`, {method: 'HEAD'});
        if (res.ok) {
          const iconBase = base === './wallpapers/' ? './assets/muse-icon.png' : '../muse/assets/muse-icon-source.png';
          return {wallpapersBase: base, iconUrl: iconBase};
        }
      } catch {
        // Try next candidate
      }
    }
    return {wallpapersBase: './wallpapers/', iconUrl: './assets/muse-icon.png'};
  }

  class MuseWebHost {
    constructor() {
      this.audio = new window.museWebAudio.MuseWebAudioEngine();
      this.wallpapersBase = './wallpapers/';
      this.catalog = [];
      this.searchFilter = '';
      this.activePackage = null;
      this.activeManifest = null;
      this.activeSettings = {};
      this.activeView = 'wallpapers';
      this.bridgeRegistry = new Map();
      this.bridgeSeq = 1;
      this.previewBridge = null;
      this.previewReady = false;
      this.mediaMeta = {...DEMO_TRACK};
      this.lyricsText = DEMO_TRACK.lyrics;
      this.hasLocalLrc = false;
      this.lyricsSearchSeq = 0;
      this.lyricCandidates = [];
      this.selectedCandidateId = null;
      this.lyricsProxyUrl = '';
      this.localApiAvailable = false;
      this.loadedDuration = 0;
      this.defaultTrackInfo = null;
      this.waitingForAudioGesture = false;
      this.exportController = null;
      this.rafId = 0;
      this.lastFrameTime = 0;
      this.lastMediaPosPush = 0;
      this.dockCollapseTimer = 0;
      this.dockHovered = false;
      this.dockSeeking = false;
      this.dockPinnedOpen = false;
      this.lightTheme = false;

      this.stageIframe = document.querySelector('#wallpaper-stage');
      this.drawerEl = document.querySelector('#hub-drawer');
      this.dockEl = document.querySelector('#mini-dock');
      this.autoplayPillEl = document.querySelector('#autoplay-pill');
      this.installGlobalBridgeFactory();
      this.purgeLegacySettings();
      this.initTheme();
      this.initDrawerWidth();
      this.bindUi();
      this.bindEarlyGesturePrearm();
    }

    bindEarlyGesturePrearm() {
      const prearm = () => {
        this.audio.armContextFromGesture();
        window.removeEventListener('pointerdown', prearm, true);
        window.removeEventListener('keydown', prearm, true);
      };
      window.addEventListener('pointerdown', prearm, true);
      window.addEventListener('keydown', prearm, true);
      this._prearmFn = prearm;
    }

    setAutoplayPillVisible(visible) {
      if (!this.autoplayPillEl) return;
      if (visible && this.mediaMeta?.title) {
        const txt = document.querySelector('#autoplay-pill-text');
        if (txt) {
          txt.textContent = this.mediaMeta.artist
            ? `点击任意处开启声音 · ${this.mediaMeta.title} — ${this.mediaMeta.artist}`
            : `点击任意处开启声音 · ${this.mediaMeta.title}`;
        }
      }
      this.autoplayPillEl.hidden = !visible;
    }

    purgeLegacySettings() {
      try {
        for (let i = localStorage.length - 1; i >= 0; i--) {
          const k = localStorage.key(i);
          if (k && /^muse-web:v[1-4]:settings:/.test(k)) {
            localStorage.removeItem(k);
          }
        }
      } catch {}
    }

    initTheme() {
      try {
        this.lightTheme = localStorage.getItem(THEME_STORAGE_KEY) === 'light';
      } catch {
        this.lightTheme = false;
      }
      this.applyTheme();
    }

    applyTheme() {
      document.documentElement.dataset.theme = this.lightTheme ? 'light' : 'dark';
      const icon = document.querySelector('#hub-theme-icon');
      if (icon) icon.setAttribute('href', this.lightTheme ? '#icon-moon' : '#icon-sun');
      try { localStorage.setItem(THEME_STORAGE_KEY, this.lightTheme ? 'light' : 'dark'); } catch {}
    }

    toggleTheme() {
      this.lightTheme = !this.lightTheme;
      this.applyTheme();
    }

    initDrawerWidth() {
      let width = 440;
      try {
        const saved = Number(localStorage.getItem(DRAWER_WIDTH_KEY));
        if (Number.isFinite(saved) && saved >= 340 && saved <= 1040) width = saved;
      } catch {}
      this.setDrawerWidth(width, false);
    }

    setDrawerWidth(widthPx, persist = true) {
      const maxW = Math.min(1040, Math.round(window.innerWidth * 0.88));
      const clamped = Math.max(340, Math.min(maxW, Math.round(widthPx)));
      document.documentElement.style.setProperty('--drawer-width', `${clamped}px`);
      this.drawerEl.classList.toggle('is-wide', clamped >= 680);
      if (persist) {
        try { localStorage.setItem(DRAWER_WIDTH_KEY, String(clamped)); } catch {}
      }
    }

    installGlobalBridgeFactory() {
      window.__museWebHost = {
        createBridge: bridgeId => {
          const entry = this.bridgeRegistry.get(bridgeId);
          return entry ? entry.bridge : null;
        }
      };
    }

    createIframeBridge(onMessageFromWallpaper) {
      const id = `b_${++this.bridgeSeq}`;
      const listeners = new Set();
      const bridge = {
        addEventListener(type, fn) {
          if (type === 'message' && typeof fn === 'function') listeners.add(fn);
        },
        removeEventListener(type, fn) {
          if (type === 'message') listeners.delete(fn);
        },
        postMessage(payload) {
          onMessageFromWallpaper(payload);
        }
      };
      const send = data => {
        for (const fn of listeners) {
          try { fn({data}); } catch (err) { console.error('[muse-web] wallpaper listener error:', err); }
        }
      };
      this.bridgeRegistry.set(id, {bridge, send});
      return {
        id,
        send,
        dispose: () => {
          listeners.clear();
          this.bridgeRegistry.delete(id);
        }
      };
    }

    async buildInjectedHtml(slug, bridgeId, forcePreserveDrawingBuffer = false) {
      const dirUrl = new URL(`${this.wallpapersBase}${slug}/`, window.location.href).href;
      const entryUrl = `${dirUrl}index.html`;
      const res = await fetch(entryUrl);
      if (!res.ok) throw new Error(`Failed to fetch wallpaper entry: ${entryUrl}`);
      const rawHtml = await res.text();

      const preserveHook = forcePreserveDrawingBuffer
        ? `const origGetContext = HTMLCanvasElement.prototype.getContext;
           HTMLCanvasElement.prototype.getContext = function(type, attrs) {
             if (type === 'webgl' || type === 'webgl2' || type === 'experimental-webgl') {
               attrs = Object.assign({}, attrs || {}, {preserveDrawingBuffer: true});
             }
             return origGetContext.call(this, type, attrs);
           };`
        : '';

      const bootstrap = `<base href="${dirUrl}"><script>
        (function(){
          ${preserveHook}
          var host = window.parent && window.parent.__museWebHost;
          if (host) {
            var b = host.createBridge('${bridgeId}');
            if (b) { window.muse = b; }
          }
        })();
      </script>`;

      if (/<head[^>]*>/i.test(rawHtml)) {
        return rawHtml.replace(/<head([^>]*)>/i, `<head$1>\n${bootstrap}`);
      }
      return `${bootstrap}\n${rawHtml}`;
    }

    async init() {
      const roots = await resolveAssetRoots();
      this.wallpapersBase = roots.wallpapersBase;
      document.querySelector('#dock-logo').src = roots.iconUrl;
      document.querySelector('#hub-logo').src = roots.iconUrl;
      const fav = document.querySelector('#favicon');
      if (fav) fav.href = roots.iconUrl;

      const catRes = await fetch('./catalog.json');
      const catData = await catRes.json();
      this.catalog = catData.wallpapers || [];
      await this.initLyricsProxy(catData.lyricsProxy || '');

      document.querySelector('#export-engine-badge').textContent =
        window.museWebExporter.supportsWebCodecs() ? 'WebCodecs MP4' : 'MediaRecorder';

      this.syncMetadataInputs();
      this.renderWallpaperList();

      const queryWall = new URLSearchParams(window.location.search).get('wallpaper');
      const initial = this.catalog.find(w => w.id === queryWall || w.slug === queryWall)
        || this.catalog.find(w => w.id === catData.defaultWallpaper)
        || this.catalog[0];
      if (initial) await this.selectWallpaper(initial.id);

      this.defaultTrackInfo = catData.defaultTrack || null;
      this.updateAudioUi();
      this.startLoop();
      if (this.defaultTrackInfo?.url) {
        await this.loadDefaultTrack(this.defaultTrackInfo);
      }
      if (!this.waitingForAudioGesture) {
        this.scheduleDockCollapse(3600);
      }
    }

    async loadDefaultTrack(trackInfo) {
      const status = document.querySelector('#audio-status');
      try {
        const {meta, duration, autoplayBlocked} = await this.audio.loadUrlTrack(trackInfo.url, trackInfo);
        this.loadedDuration = duration;
        this.mediaMeta = meta;
        this.lyricsText = '';
        this.hasLocalLrc = false;
        this.lyricCandidates = [];
        this.selectedCandidateId = null;
        this.renderLyricCandidates();
        document.querySelector('#player-filename').textContent = `${meta.title} — ${meta.artist} (CC BY 3.0)`;
        const defaultEnd = Math.min(duration || 15, 15);
        document.querySelector('#export-start').value = '0';
        document.querySelector('#export-end').value = defaultEnd.toFixed(1);
        this.syncMetadataInputs();
        document.querySelector('#lyrics-badge').textContent = '纯音乐';
        document.querySelector('#lyrics-status').textContent = trackInfo.credit || 'Music: Sea Breeze by Roa (CC BY 3.0)';

        if (autoplayBlocked) {
          this.waitingForAudioGesture = true;
          this.bindAutoplayUnlock();
          this.setAutoplayPillVisible(true);
          status.textContent = `默认曲目已就绪：${meta.title} — ${meta.artist}（CC BY 3.0），点击页面任意位置或播放键即可开始播放。`;
          clearTimeout(this.dockCollapseTimer);
          this.dockEl.classList.remove('is-collapsed');
        } else {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          status.textContent = `正在播放默认曲目：${meta.title} — ${meta.artist}（CC BY 3.0 · ${formatTime(duration)}）`;
        }
        this.pushMediaToPreview();
        this.updateAudioUi();
      } catch {
        this.waitingForAudioGesture = false;
        this.setAutoplayPillVisible(false);
        status.textContent = '当前使用内置合成律动演示；拖入本地音频可播放并分析频谱。';
      }
    }

    bindAutoplayUnlock() {
      if (this._unlockBound) return;
      this._unlockBound = true;
      const onGesture = async () => {
        if (!this.waitingForAudioGesture) {
          cleanup();
          return;
        }
        const ok = await this.audio.unlockDefaultTrack();
        if (ok) {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          cleanup();
          document.querySelector('#audio-status').textContent =
            `正在播放默认曲目：${this.mediaMeta.title} — ${this.mediaMeta.artist}（CC BY 3.0 · ${formatTime(this.loadedDuration)}）`;
          this.pushMediaToPreview();
          this.updateAudioUi();
          this.scheduleDockCollapse(3200);
        }
      };
      const cleanup = () => {
        this._unlockBound = false;
        this._gestureUnlockFn = null;
        window.removeEventListener('pointerdown', onGesture, true);
        window.removeEventListener('keydown', onGesture, true);
        try {
          const iwin = this.stageIframe?.contentWindow;
          if (iwin) {
            iwin.removeEventListener('pointerdown', onGesture, true);
            iwin.removeEventListener('keydown', onGesture, true);
          }
        } catch {}
      };
      window.addEventListener('pointerdown', onGesture, true);
      window.addEventListener('keydown', onGesture, true);
      try {
        const iwin = this.stageIframe?.contentWindow;
        if (iwin) {
          iwin.addEventListener('pointerdown', onGesture, true);
          iwin.addEventListener('keydown', onGesture, true);
        }
      } catch {}
      this._gestureUnlockFn = onGesture;
    }

    loadSavedSettings(manifest) {
      const defaults = {};
      for (const item of manifest.settings || []) defaults[item.key] = item.default;
      try {
        const raw = localStorage.getItem(STORAGE_PREFIX + manifest.id);
        if (raw) {
          const parsed = JSON.parse(raw);
          for (const item of manifest.settings || []) {
            if (Object.prototype.hasOwnProperty.call(parsed, item.key)) defaults[item.key] = parsed[item.key];
          }
        }
      } catch {}
      return defaults;
    }

    saveSettings() {
      if (!this.activeManifest) return;
      try { localStorage.setItem(STORAGE_PREFIX + this.activeManifest.id, JSON.stringify(this.activeSettings)); } catch {}
    }

    async selectWallpaper(id) {
      const pkg = this.catalog.find(w => w.id === id);
      if (!pkg) return;
      this.activePackage = pkg;
      this.previewReady = false;
      if (this.previewBridge) {
        this.previewBridge.dispose();
        this.previewBridge = null;
      }

      const manifestRes = await fetch(`${this.wallpapersBase}${pkg.slug}/wallpaper.json`);
      this.activeManifest = await manifestRes.json();
      this.activeSettings = this.loadSavedSettings(this.activeManifest);
      this.audio.configureFromWallpaperSettings(this.activeSettings);

      const bridgeHandle = this.createIframeBridge(msg => {
        if (msg?.type === 'ready') {
          this.previewReady = true;
          bridgeHandle.send({type: 'settings', version: 1, values: this.activeSettings});
          this.pushMediaToPreview();
        }
      });
      this.previewBridge = bridgeHandle;

      const html = await this.buildInjectedHtml(pkg.slug, bridgeHandle.id, false);
      this.stageIframe.onload = () => {
        try {
          const iwin = this.stageIframe.contentWindow;
          if (iwin) {
            if (this._prearmFn) {
              iwin.addEventListener('pointerdown', this._prearmFn, {once: true, capture: true});
              iwin.addEventListener('keydown', this._prearmFn, {once: true, capture: true});
            }
            if (this._gestureUnlockFn && this.waitingForAudioGesture) {
              iwin.addEventListener('pointerdown', this._gestureUnlockFn, true);
              iwin.addEventListener('keydown', this._gestureUnlockFn, true);
            }
          }
        } catch {}
      };
      this.stageIframe.srcdoc = html;

      document.querySelector('#current-thumb').src = `${this.wallpapersBase}${pkg.slug}/${pkg.thumbnail || 'thumbnail.png'}`;
      document.querySelector('#current-name').textContent = pkg.name;
      document.querySelector('#current-subtitle').textContent = pkg.subtitle || '';
      document.querySelector('#settings-wallpaper-name').textContent = `${pkg.name} · 参数`;

      this.renderWallpaperList();
      this.renderSettingsPanel();
      this.syncLyricsOffsetUi();
      this.updateDockTrackLabel();
    }

    syncLyricsOffsetUi() {
      const val = Number(this.activeSettings?.lyricsOffsetMs || 0);
      const el = document.querySelector('#lyrics-offset-val');
      if (el) el.textContent = `${val > 0 ? '+' : ''}${Math.round(val)} ms`;
    }

    pushMediaToPreview() {
      if (!this.previewBridge || !this.previewReady) return;
      this.previewBridge.send({
        type: 'media',
        version: 1,
        title: this.mediaMeta.title || '',
        artist: this.mediaMeta.artist || '',
        album: this.mediaMeta.album || '',
        cover: this.mediaMeta.cover || '',
        lyrics: this.lyricsText || ''
      });
      this.pushMediaPositionToPreview(performance.now() / 1000, true);
    }

    pushMediaPositionToPreview(nowSec, force = false) {
      if (!this.previewBridge || !this.previewReady) return;
      if (!force && nowSec - this.lastMediaPosPush < 0.12) return;
      this.lastMediaPosPush = nowSec;
      if (this.audio.mode === 'file') {
        this.previewBridge.send({
          type: 'mediaPosition',
          version: 1,
          position: this.audio.audioEl.currentTime || 0,
          duration: Number.isFinite(this.audio.audioEl.duration) ? this.audio.audioEl.duration : 0,
          playing: !this.audio.audioEl.paused,
          rate: this.audio.audioEl.playbackRate || 1
        });
      } else if (this.audio.mode === 'demo') {
        const cycle = 27.5;
        this.previewBridge.send({
          type: 'mediaPosition',
          version: 1,
          position: nowSec % cycle,
          duration: cycle,
          playing: true,
          rate: 1
        });
      }
    }

    startLoop() {
      const seekBar = document.querySelector('#seek-bar');
      const dockSeek = document.querySelector('#dock-seek');
      const timeCurrent = document.querySelector('#time-current');
      const timeTotal = document.querySelector('#time-total');
      const dockTime = document.querySelector('#dock-time');
      let lastUiSync = 0;

      const tick = nowMs => {
        this.rafId = requestAnimationFrame(tick);
        const nowSec = nowMs / 1000;
        const limitFps = Number(this.activeSettings?.frameRate);
        if (Number.isFinite(limitFps) && limitFps > 0 && this.lastFrameTime) {
          const minStep = (1 / limitFps) - 0.002;
          if ((nowSec - this.lastFrameTime) < minStep) return;
        }
        const delta = this.lastFrameTime ? Math.min(0.1, Math.max(0.001, nowSec - this.lastFrameTime)) : 1 / 60;
        this.lastFrameTime = nowSec;

        if (this.previewBridge && this.previewReady) {
          const audioMsg = this.audio.sampleFrame(nowSec);
          if (audioMsg && audioMsg.fresh !== false) this.previewBridge.send(audioMsg);
          this.pushMediaPositionToPreview(nowSec, false);
          this.previewBridge.send({
            type: 'frame',
            version: 1,
            mode: 'realtime',
            timestamp: nowSec,
            delta
          });
        }

        if (nowSec - lastUiSync >= 0.25 && this.audio.mode === 'file' && Number.isFinite(this.audio.audioEl.duration)) {
          lastUiSync = nowSec;
          const cur = this.audio.audioEl.currentTime || 0;
          const dur = this.audio.audioEl.duration;
          if (document.activeElement !== seekBar) {
            seekBar.max = dur.toFixed(1);
            seekBar.value = cur.toFixed(1);
          }
          if (!this.dockSeeking && document.activeElement !== dockSeek) {
            dockSeek.max = dur.toFixed(1);
            dockSeek.value = cur.toFixed(1);
          }
          const curStr = formatTime(cur);
          const durStr = formatTime(dur);
          timeCurrent.textContent = curStr;
          timeTotal.textContent = durStr;
          dockTime.textContent = `${curStr} / ${durStr}`;
        }
      };
      this.rafId = requestAnimationFrame(tick);
    }

    renderWallpaperList() {
      const list = document.querySelector('#wallpaper-list');
      list.innerHTML = '';
      const q = this.searchFilter.trim().toLowerCase();
      const filtered = this.catalog.filter(pkg => {
        if (!q) return true;
        return `${pkg.name} ${pkg.subtitle || ''} ${pkg.description || ''}`.toLowerCase().includes(q);
      });
      document.querySelector('#wallpaper-count').textContent = `${filtered.length} 个壁纸`;

      for (const pkg of filtered) {
        const active = this.activePackage?.id === pkg.id;
        const tile = document.createElement('button');
        tile.type = 'button';
        tile.className = 'wallpaper-tile' + (active ? ' is-selected' : '');
        const thumbUrl = `${this.wallpapersBase}${pkg.slug}/${pkg.thumbnail || 'thumbnail.png'}`;
        tile.innerHTML = `
          <img src="${thumbUrl}" alt="${pkg.name}" loading="lazy">
          <div class="wallpaper-tile-foot">
            <strong>${pkg.name}</strong>
            ${active ? '<span class="active-tag">使用中</span>' : ''}
          </div>`;
        tile.addEventListener('click', () => {
          if (active) this.switchView('settings');
          else this.selectWallpaper(pkg.id);
        });
        list.appendChild(tile);
      }
    }

    renderSettingsPanel() {
      const root = document.querySelector('#settings-root');
      root.innerHTML = '';
      if (!this.activeManifest) return;
      const schema = (this.activeManifest.settings || []).filter(s => !DESKTOP_ONLY_KEYS.has(s.key));
      const {roots} = planSettingsTree(schema);

      const groups = new Map();
      for (const node of roots) {
        const groupName = node.setting.group || '常规';
        if (!groups.has(groupName)) groups.set(groupName, []);
        groups.get(groupName).push(node);
      }

      const renderNode = (node, container, isChild) => {
        const s = node.setting;
        if (!isVisibleWhen(s, this.activeSettings)) return;

        const wrap = document.createElement('div');
        wrap.className = 'setting-item' + (isChild ? ' is-child' : '');

        if (s.type === 'boolean') {
          const row = document.createElement('label');
          row.className = 'toggle-row';
          const label = document.createElement('span');
          label.textContent = s.label || s.key;
          const input = document.createElement('input');
          input.type = 'checkbox';
          input.checked = Boolean(this.activeSettings[s.key]);
          input.addEventListener('change', () => this.updateSetting(s.key, input.checked, true));
          row.append(label, input);
          wrap.appendChild(row);
        } else if (s.type === 'select') {
          const head = document.createElement('div');
          head.className = 'setting-head';
          head.textContent = s.label || s.key;
          const select = document.createElement('select');
          select.className = 'select-input';
          for (const opt of s.options || []) {
            const option = document.createElement('option');
            option.value = String(opt.value);
            option.textContent = opt.label || String(opt.value);
            option.selected = String(this.activeSettings[s.key]) === String(opt.value);
            select.appendChild(option);
          }
          select.addEventListener('change', () => {
            const matched = (s.options || []).find(o => String(o.value) === select.value);
            this.updateSetting(s.key, matched ? matched.value : select.value, true);
          });
          wrap.append(head, select);
        } else if (s.type === 'color') {
          const head = document.createElement('div');
          head.className = 'setting-head';
          head.textContent = s.label || s.key;
          const row = document.createElement('div');
          row.className = 'color-row';
          const picker = document.createElement('input');
          picker.type = 'color';
          picker.value = String(this.activeSettings[s.key] || s.default || '#32c3d8');
          const code = document.createElement('span');
          code.className = 'setting-val';
          code.textContent = picker.value.toUpperCase();
          picker.addEventListener('input', () => {
            code.textContent = picker.value.toUpperCase();
            this.updateSetting(s.key, picker.value, false);
          });
          row.append(picker, code);
          wrap.append(head, row);
        } else if (s.type === 'number') {
          const head = document.createElement('div');
          head.className = 'setting-head';
          const lbl = document.createElement('span');
          lbl.textContent = s.label || s.key;
          const valEl = document.createElement('span');
          valEl.className = 'setting-val';
          const curVal = Number(this.activeSettings[s.key] ?? s.default ?? 0);
          valEl.textContent = Number.isInteger(curVal) ? String(curVal) : curVal.toFixed(2);
          head.append(lbl, valEl);

          const range = document.createElement('input');
          range.type = 'range';
          range.className = 'range-input';
          range.min = String(s.min ?? 0);
          range.max = String(s.max ?? 100);
          range.step = String(s.step ?? 0.05);
          range.value = String(curVal);
          range.addEventListener('input', () => {
            const next = Number(range.value);
            valEl.textContent = Number.isInteger(next) ? String(next) : next.toFixed(2);
            this.updateSetting(s.key, next, false);
          });
          wrap.append(head, range);
        }

        container.appendChild(wrap);
        for (const child of node.children || []) renderNode(child, container, true);
      };

      for (const [groupName, nodes] of groups) {
        const card = document.createElement('div');
        card.className = 'hub-card';
        const title = document.createElement('div');
        title.className = 'settings-group-title';
        title.textContent = groupName;
        const list = document.createElement('div');
        list.className = 'setting-list';
        for (const node of nodes) renderNode(node, list, false);
        if (list.children.length > 0) {
          card.append(title, list);
          root.appendChild(card);
        }
      }
    }

    updateSetting(key, value, rerenderTree) {
      this.activeSettings[key] = value;
      this.saveSettings();
      this.audio.configureFromWallpaperSettings(this.activeSettings);
      if (key === 'lyricsOffsetMs') this.syncLyricsOffsetUi();
      if (this.previewBridge && this.previewReady) {
        this.previewBridge.send({type: 'settings', version: 1, values: {[key]: value}});
      }
      if (rerenderTree) this.renderSettingsPanel();
    }

    resetActiveSettings() {
      if (!this.activeManifest) return;
      const defaults = {};
      for (const item of this.activeManifest.settings || []) defaults[item.key] = item.default;
      this.activeSettings = defaults;
      this.saveSettings();
      this.audio.configureFromWallpaperSettings(this.activeSettings);
      this.syncLyricsOffsetUi();
      if (this.previewBridge && this.previewReady) {
        this.previewBridge.send({type: 'settings', version: 1, values: this.activeSettings});
      }
      this.renderSettingsPanel();
    }

    syncMetadataInputs() {
      document.querySelector('#meta-title').value = this.mediaMeta.title || '';
      document.querySelector('#meta-artist').value = this.mediaMeta.artist || '';
    }

    updateAudioUi() {
      const modeLabel = {
        demo: '合成演示',
        file: '本地播放器',
        capture: '系统音频',
        mic: '麦克风'
      }[this.audio.mode] || '合成演示';

      document.querySelector('#audio-mode-badge').textContent = modeLabel;
      for (const m of ['demo', 'file', 'capture', 'mic']) {
        document.querySelector(`#mode-${m}`)?.classList.toggle('is-active', this.audio.mode === m);
      }
      document.querySelector('#dock-mode-file').classList.toggle('is-active', this.audio.mode === 'file');
      document.querySelector('#dock-mode-mic').classList.toggle('is-active', this.audio.mode === 'mic');
      document.querySelector('#dock-mode-capture').classList.toggle('is-active', this.audio.mode === 'capture');

      const isFile = this.audio.mode === 'file';
      const isPlaying = isFile && !this.audio.audioEl.paused;
      document.querySelector('#player-card').hidden = !isFile;
      document.querySelector('#dock-play-icon').setAttribute('href', isPlaying ? '#icon-pause' : '#icon-play');
      document.querySelector('#player-toggle').textContent = isPlaying ? '暂停' : '播放';

      const dockSeek = document.querySelector('#dock-seek');
      dockSeek.disabled = !isFile;
      if (!isFile) {
        dockSeek.value = '0';
        document.querySelector('#dock-time').textContent = modeLabel;
      }

      const dot = document.querySelector('#dock-orb-dot');
      dot.dataset.state = isFile ? (isPlaying ? 'playing' : 'paused') : 'live';

      const prereq = document.querySelector('#export-prereq');
      const exportBtn = document.querySelector('#export-start-btn');
      if ((this.audio.fileBuffer || this.audio.fileUrl) && this.loadedDuration > 0) {
        prereq.hidden = true;
        exportBtn.disabled = Boolean(this.exportController);
      } else {
        prereq.hidden = false;
        exportBtn.disabled = true;
      }
      this.updateDockTrackLabel();
    }

    updateDockTrackLabel() {
      const label = document.querySelector('#dock-track');
      if (this.waitingForAudioGesture && this.mediaMeta.title) {
        label.textContent = `点击播放 · ${this.mediaMeta.title} · ${this.mediaMeta.artist}`;
      } else if (this.audio.mode === 'file') {
        const title = this.mediaMeta.title || this.audio.fileName || '本地曲目';
        label.textContent = this.mediaMeta.artist ? `${title} · ${this.mediaMeta.artist}` : title;
      } else if (this.audio.mode === 'capture') {
        label.textContent = '系统 / 标签页音频';
      } else if (this.audio.mode === 'mic') {
        label.textContent = '麦克风实时采集';
      } else {
        label.textContent = `演示 · ${this.activePackage?.name || 'muse'}`;
      }
    }

    async initLyricsProxy(catalogDefault) {
      const qProxy = new URLSearchParams(window.location.search).get('lyricsProxy');
      let saved = '';
      try { saved = localStorage.getItem(PROXY_STORAGE_KEY) || ''; } catch {}
      this.lyricsProxyUrl = (qProxy || saved || catalogDefault || '').trim();
      const input = document.querySelector('#lyrics-proxy-input');
      if (input) input.value = this.lyricsProxyUrl;

      // Probe same-origin /api/lyrics only on localhost dev servers (never causes 404 on GitHub Pages)
      const isLocal = location.hostname === '127.0.0.1' || location.hostname === 'localhost';
      if (!this.lyricsProxyUrl && isLocal && location.port === '8787') {
        try {
          const probe = await fetch('/api/lyrics?ping=1');
          if (probe.ok) {
            const data = await probe.json().catch(() => null);
            if (data && data.ok) this.localApiAvailable = true;
          }
        } catch {
          this.localApiAvailable = false;
        }
      }
    }

    activeLyricsProxyUrl() {
      if (this.lyricsProxyUrl) return this.lyricsProxyUrl;
      if (this.localApiAvailable) return '/api/lyrics';
      return '';
    }

    renderLyricCandidates() {
      const box = document.querySelector('#lyric-candidates');
      box.innerHTML = '';
      if (!this.lyricCandidates.length) {
        box.hidden = true;
        return;
      }
      box.hidden = false;
      for (const item of this.lyricCandidates.slice(0, 5)) {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'lyric-cand-btn' + (item.id === this.selectedCandidateId ? ' is-selected' : '');
        const dur = Number.isFinite(item.duration) && item.duration > 0 ? formatTime(item.duration) : '';
        const srcTag = item.source ? `[${item.source}] ` : '';
        btn.innerHTML = `<span>${srcTag}${item.trackName}${item.artistName ? ` · ${item.artistName}` : ''}</span><span class="muted">${dur}</span>`;
        btn.addEventListener('click', () => {
          this.selectedCandidateId = item.id;
          this.lyricsText = item.syncedLyrics;
          this.hasLocalLrc = false;
          document.querySelector('#lyrics-badge').textContent = item.source || 'LRCLIB';
          document.querySelector('#lyrics-status').textContent = `已切换歌词：${item.trackName}${item.artistName ? ` — ${item.artistName}` : ''}`;
          this.pushMediaToPreview();
          this.renderLyricCandidates();
        });
        box.appendChild(btn);
      }
    }

    async handleAudioFile(file, skipAutoLyrics = false) {
      const status = document.querySelector('#audio-status');
      status.textContent = `正在加载 ${file.name}...`;
      this.expandDockTemporarily();
      try {
        const {meta, duration} = await this.audio.loadLocalFile(file);
        this.loadedDuration = duration;
        this.mediaMeta = meta;
        this.lyricCandidates = [];
        this.selectedCandidateId = null;
        this.renderLyricCandidates();

        document.querySelector('#player-filename').textContent = file.name;
        const defaultEnd = Math.min(duration || 15, 15);
        document.querySelector('#export-start').value = '0';
        document.querySelector('#export-end').value = defaultEnd.toFixed(1);
        this.syncMetadataInputs();

        if (!this.hasLocalLrc) {
          if (meta.embeddedLyrics) {
            this.lyricsText = meta.embeddedLyrics;
            document.querySelector('#lyrics-badge').textContent = '内嵌歌词';
            document.querySelector('#lyrics-status').textContent = `已读取音频文件内嵌同步歌词。`;
          } else {
            this.lyricsText = '';
            document.querySelector('#lyrics-badge').textContent = '检索中';
            document.querySelector('#lyrics-status').textContent = `正在为「${cleanTrackTitle(meta.title) || meta.title}」自动检索同步歌词...`;
          }
        }

        this.pushMediaToPreview();
        this.updateAudioUi();
        status.textContent = `本地播放中：${file.name}（${formatTime(duration)}）`;

        if (!skipAutoLyrics && !this.hasLocalLrc && !meta.embeddedLyrics) {
          this.fetchLrclibLyrics(true);
        }
      } catch (err) {
        status.textContent = `加载音频失败：${err.message}`;
      }
    }

    async handleLrcFile(file) {
      const text = await file.text();
      this.lyricsSearchSeq++;
      this.lyricsText = text;
      this.hasLocalLrc = true;
      this.lyricCandidates = [];
      this.selectedCandidateId = null;
      this.renderLyricCandidates();
      document.querySelector('#lyrics-badge').textContent = '本地 LRC';
      document.querySelector('#lyrics-status').textContent = `已加载本地同步歌词：${file.name}`;
      this.pushMediaToPreview();
    }

    async queryProxyLyrics(proxyBase, title, artist, durationSec) {
      const sep = proxyBase.includes('?') ? '&' : '?';
      const params = new URLSearchParams({title});
      if (artist) params.set('artist', artist);
      if (durationSec > 0) params.set('duration', String(Math.round(durationSec)));
      const res = await fetch(`${proxyBase}${sep}${params.toString()}`);
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const json = await res.json();
      const items = Array.isArray(json?.items) ? json.items : [];
      return items.filter(x => typeof x.syncedLyrics === 'string' && x.syncedLyrics.trim().length > 0);
    }

    async queryLrclibUrl(paramsObj) {
      const params = new URLSearchParams(paramsObj);
      const res = await fetch(`https://lrclib.net/api/search?${params.toString()}`);
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const items = await res.json();
      if (!Array.isArray(items)) return [];
      return items
        .filter(x => typeof x.syncedLyrics === 'string' && x.syncedLyrics.trim().length > 0)
        .map(x => ({...x, id: `lrclib:${x.id}`, source: 'LRCLIB'}));
    }

    async fetchLrclibLyrics(isAuto = false) {
      const rawTitle = (document.querySelector('#meta-title').value || this.mediaMeta.title || '').trim();
      const rawArtist = (document.querySelector('#meta-artist').value || this.mediaMeta.artist || '').trim();
      const status = document.querySelector('#lyrics-status');
      const badge = document.querySelector('#lyrics-badge');
      if (!rawTitle) {
        status.textContent = '请先输入歌曲名称再检索歌词。';
        return;
      }

      const seq = ++this.lyricsSearchSeq;
      const cleanedTitle = cleanTrackTitle(rawTitle) || rawTitle;
      const cleanedArtist = cleanTrackTitle(rawArtist) || rawArtist;
      const proxyUrl = this.activeLyricsProxyUrl();
      badge.textContent = '检索中';
      status.textContent = proxyUrl
        ? `正在从 QQ 音乐 / 网易云 / LRCLIB 检索「${cleanedTitle}」...`
        : `正在从 LRCLIB 检索「${cleanedTitle}」的同步歌词...`;

      try {
        const seen = new Map();

        // 1. Optional proxy (QQ Music + NetEase Cloud Music)
        if (proxyUrl) {
          const suffixStripped = stripFilenameSuffix(rawTitle) || rawTitle;
          const proxyQueries = [[suffixStripped, cleanedArtist]];
          if (cleanedTitle !== suffixStripped) proxyQueries.push([cleanedTitle, cleanedArtist]);
          for (const [pt, pa] of proxyQueries) {
            if (seq !== this.lyricsSearchSeq) return;
            try {
              const pItems = await this.queryProxyLyrics(proxyUrl, pt, pa, this.loadedDuration);
              for (const item of pItems) {
                if (!seen.has(item.id)) seen.set(item.id, item);
              }
              if ([...seen.values()].some(it => isReliableAutoMatch(it, suffixStripped, cleanedArtist, this.loadedDuration) ||
                                               isReliableAutoMatch(it, cleanedTitle, cleanedArtist, this.loadedDuration))) {
                break;
              }
            } catch {
              // Fall back cleanly to LRCLIB
            }
          }
        }

        // 2. Open LRCLIB fallback / supplement
        const hasReliableAlready = [...seen.values()].some(it => isReliableAutoMatch(it, cleanedTitle, cleanedArtist, this.loadedDuration));
        if (!hasReliableAlready) {
          const queries = [];
          if (cleanedArtist) queries.push({track_name: cleanedTitle, artist_name: cleanedArtist});
          if (cleanedArtist) queries.push({q: `${cleanedTitle} ${cleanedArtist}`});
          queries.push({q: cleanedTitle});
          for (const qObj of queries) {
            if (seq !== this.lyricsSearchSeq) return;
            try {
              const items = await this.queryLrclibUrl(qObj);
              for (const item of items) {
                if (!seen.has(item.id)) seen.set(item.id, item);
              }
              if (seen.size >= 4) break;
            } catch {
              // Continue remaining queries
            }
          }
        }
        if (seq !== this.lyricsSearchSeq) return;

        const candidates = [...seen.values()].sort(
          (a, b) => scoreLyricCandidate(b, cleanedTitle, cleanedArtist, this.loadedDuration) -
                    scoreLyricCandidate(a, cleanedTitle, cleanedArtist, this.loadedDuration)
        );
        this.lyricCandidates = candidates;
        if (!candidates.length) {
          this.selectedCandidateId = null;
          this.renderLyricCandidates();
          badge.textContent = '无歌词';
          status.textContent = isAuto
            ? `未找到「${cleanedTitle}」的同步歌词，可修改歌名后重试或直接拖入 .lrc 文件。`
            : '未找到匹配的逐行同步歌词，可简化歌名重试或导入本地 .lrc 文件。';
          return;
        }

        const best = candidates[0];
        const reliable = isReliableAutoMatch(best, cleanedTitle, cleanedArtist, this.loadedDuration);
        if (isAuto && !reliable) {
          this.selectedCandidateId = null;
          this.lyricsText = '';
          badge.textContent = '需确认版本';
          const candDur = Number.isFinite(best.duration) && best.duration > 0 ? formatTime(best.duration) : '未知';
          const trackDur = this.loadedDuration > 0 ? formatTime(this.loadedDuration) : '未知';
          status.textContent = `未找到与当前版本（${cleanedArtist || '当前曲目'} · ${trackDur}）精确匹配的歌词。下方找到其他版本（${best.source || 'LRCLIB'} · ${best.artistName || '其他歌手'} · ${candDur}），可点选试用或拖入本地 .lrc。`;
          this.pushMediaToPreview();
          this.renderLyricCandidates();
          return;
        }

        this.selectedCandidateId = best.id;
        this.lyricsText = best.syncedLyrics;
        this.hasLocalLrc = false;
        badge.textContent = best.source || 'LRCLIB';
        const durWarn = this.loadedDuration > 0 && Number.isFinite(best.duration) && Math.abs(best.duration - this.loadedDuration) > 8
          ? `（注意：歌词时长 ${formatTime(best.duration)} 与音频 ${formatTime(this.loadedDuration)} 有差异，可用上方时间校准微调或换选版本）`
          : '';
        status.textContent = `已匹配（${best.source || 'LRCLIB'}）：${best.trackName}${best.artistName ? ` — ${best.artistName}` : ''}${durWarn}`;
        this.pushMediaToPreview();
        this.renderLyricCandidates();
      } catch (err) {
        if (seq !== this.lyricsSearchSeq) return;
        badge.textContent = '离线';
        status.textContent = `歌词检索失败（${err.message}），可直接拖入本地 .lrc 文件。`;
      }
    }

    async mountExportIframe(width, height) {
      const iframe = document.createElement('iframe');
      iframe.setAttribute('aria-hidden', 'true');
      iframe.style.cssText = `position:fixed;left:-99999px;top:0;width:${width}px;height:${height}px;border:0;opacity:0.01;pointer-events:none;`;
      document.body.appendChild(iframe);

      let resolveReady;
      const readyPromise = new Promise(r => { resolveReady = r; });
      const pendingFrames = new Map();

      const bridgeHandle = this.createIframeBridge(msg => {
        if (msg?.type === 'ready') resolveReady();
        else if (msg?.type === 'frameDone' && Number.isInteger(msg.frameIndex)) {
          const cb = pendingFrames.get(msg.frameIndex);
          if (cb) { pendingFrames.delete(msg.frameIndex); cb(); }
        }
      });

      const html = await this.buildInjectedHtml(this.activePackage.slug, bridgeHandle.id, true);
      iframe.srcdoc = html;
      await Promise.race([readyPromise, new Promise((_, rej) => setTimeout(() => rej(new Error('导出画布初始化超时')), 15000))]);

      return {
        iframe,
        send: data => bridgeHandle.send(data),
        stepOfflineFrame: (frameIndex, timestamp, delta, warmup) => new Promise(resolve => {
          const timer = setTimeout(() => { pendingFrames.delete(frameIndex); resolve(); }, 1500);
          pendingFrames.set(frameIndex, () => { clearTimeout(timer); resolve(); });
          bridgeHandle.send({type: 'frame', version: 1, mode: 'offline', timestamp, delta, frameIndex, warmup});
        }),
        dispose: () => {
          pendingFrames.clear();
          bridgeHandle.dispose();
          iframe.remove();
        }
      };
    }

    async startExport() {
      if ((!this.audio.fileBuffer && !this.audio.fileUrl) || !this.activePackage) return;
      const [width, height] = document.querySelector('#export-res').value.split('x').map(Number);
      const fps = Number(document.querySelector('#export-fps').value) || 30;
      const startSec = Math.max(0, Number(document.querySelector('#export-start').value) || 0);
      const endSec = Math.max(startSec + 0.5, Number(document.querySelector('#export-end').value) || this.loadedDuration);

      const startBtn = document.querySelector('#export-start-btn');
      const cancelBtn = document.querySelector('#export-cancel-btn');
      const progressWrap = document.querySelector('#export-progress-wrap');
      const progressFill = document.querySelector('#export-progress-fill');
      const progressText = document.querySelector('#export-progress-text');
      const resultBox = document.querySelector('#export-result');

      this.exportController = new AbortController();
      startBtn.disabled = true;
      cancelBtn.hidden = false;
      progressWrap.hidden = false;
      resultBox.hidden = true;
      resultBox.classList.remove('is-error');
      progressFill.style.width = '2%';
      progressText.textContent = '准备离线导出...';

      const wasPlaying = this.audio.mode === 'file' && !this.audio.audioEl.paused;
      if (wasPlaying) this.audio.audioEl.pause();

      try {
        const result = await window.museWebExporter.exportOfflineMp4({
          mountExportIframe: (w, h) => this.mountExportIframe(w, h),
          audioEngine: this.audio,
          settings: {...this.activeSettings},
          mediaMeta: {...this.mediaMeta},
          lyrics: this.lyricsText,
          startSec,
          endSec,
          width,
          height,
          fps,
          signal: this.exportController.signal,
          onProgress: ({percent, detail}) => {
            progressFill.style.width = `${Math.max(0, Math.min(100, percent))}%`;
            progressText.textContent = detail;
          }
        });

        const safeName = (this.mediaMeta.title || this.activePackage.slug || 'muse-export').replace(/[\\/:*?"<>|]+/g, '_');
        const downloadUrl = URL.createObjectURL(result.blob);
        const a = document.createElement('a');
        a.href = downloadUrl;
        a.download = `${safeName}-${width}x${height}-${fps}fps.${result.extension}`;
        document.body.appendChild(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(downloadUrl), 60_000);

        const sizeMb = (result.blob.size / (1024 * 1024)).toFixed(2);
        resultBox.textContent = `导出完成：${a.download}（${sizeMb} MB · ${result.engine}）`;
        resultBox.hidden = false;
      } catch (err) {
        if (err?.name === 'AbortError') resultBox.textContent = '已取消导出。';
        else {
          resultBox.textContent = `导出失败：${err?.message || err}`;
          resultBox.classList.add('is-error');
        }
        resultBox.hidden = false;
      } finally {
        this.exportController = null;
        cancelBtn.hidden = true;
        this.updateAudioUi();
      }
    }

    scheduleDockCollapse(delayMs = 3200) {
      clearTimeout(this.dockCollapseTimer);
      if (this.dockHovered || this.dockSeeking || this.dockPinnedOpen || this.waitingForAudioGesture) {
        this.dockEl.classList.remove('is-collapsed');
        return;
      }
      this.dockCollapseTimer = setTimeout(() => {
        if (!this.dockHovered && !this.dockSeeking && !this.dockPinnedOpen && !this.waitingForAudioGesture) {
          this.dockEl.classList.add('is-collapsed');
        }
      }, delayMs);
    }

    expandDockTemporarily(delayMs = 3800) {
      this.dockEl.classList.remove('is-collapsed');
      this.scheduleDockCollapse(delayMs);
    }

    setDrawerOpen(open, viewName = null) {
      this.drawerEl.classList.toggle('is-open', open);
      document.querySelector('#dock-open-hub').classList.toggle('is-active', open);
      if (open && viewName) this.switchView(viewName);
    }

    switchView(viewName) {
      this.activeView = viewName;
      for (const view of document.querySelectorAll('.hub-view')) {
        view.classList.toggle('is-active', view.dataset.view === viewName);
      }
      for (const btn of document.querySelectorAll('.hub-nav-btn')) {
        btn.classList.toggle('is-active', btn.dataset.nav === viewName);
      }
    }

    async activateMode(mode) {
      const status = document.querySelector('#audio-status');
      if (mode === 'demo') {
        this.audio.setModeDemo();
        this.mediaMeta = {...DEMO_TRACK};
        if (!this.hasLocalLrc) {
          this.lyricsText = DEMO_TRACK.lyrics;
          document.querySelector('#lyrics-badge').textContent = '示例歌词';
        }
        this.syncMetadataInputs();
        this.pushMediaToPreview();
        this.updateAudioUi();
        status.textContent = '当前使用内置合成律动演示。';
        return;
      }
      if (mode === 'file') {
        if (this.waitingForAudioGesture) {
          const ok = await this.audio.unlockDefaultTrack();
          if (ok) {
            this.waitingForAudioGesture = false;
            this.setAutoplayPillVisible(false);
            this.pushMediaToPreview();
            this.updateAudioUi();
            this.scheduleDockCollapse(3200);
            return;
          }
        }
        if (this.audio.mode !== 'file' && (this.audio.fileBuffer || this.audio.fileUrl)) {
          this.audio.resumeLocalFile();
          this.pushMediaToPreview();
          this.updateAudioUi();
          status.textContent = `继续播放曲目：${this.mediaMeta.title || this.audio.fileName}`;
          return;
        }
        // Clicking local-player mode while already active (or when no file is loaded) opens the file picker directly
        document.querySelector('#audio-file-input').click();
        return;
      }
      if (mode === 'capture') {
        try {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          await this.audio.startSystemCapture();
          this.updateAudioUi();
          status.textContent = '正在实时采集共享的系统或浏览器标签页音频。';
        } catch (err) {
          status.textContent = `系统音频采集失败：${err.message}`;
        }
        return;
      }
      if (mode === 'mic') {
        try {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          await this.audio.startMicrophone();
          this.updateAudioUi();
          status.textContent = '正在实时采集麦克风输入（已开启防静音拉流与前级增益）。';
        } catch (err) {
          status.textContent = `麦克风采集失败：${err.message}`;
        }
      }
    }

    bindDrawerResize() {
      const handle = document.querySelector('#drawer-resize-handle');
      let dragging = false;
      handle.addEventListener('pointerdown', ev => {
        ev.preventDefault();
        dragging = true;
        document.body.classList.add('is-resizing');
        handle.setPointerCapture?.(ev.pointerId);
      });
      window.addEventListener('pointermove', ev => {
        if (!dragging) return;
        const desiredWidth = window.innerWidth - ev.clientX;
        this.setDrawerWidth(desiredWidth, false);
      });
      const finish = () => {
        if (!dragging) return;
        dragging = false;
        document.body.classList.remove('is-resizing');
        const cur = parseFloat(getComputedStyle(this.drawerEl).width);
        if (Number.isFinite(cur)) this.setDrawerWidth(cur, true);
      };
      window.addEventListener('pointerup', finish);
      window.addEventListener('pointercancel', finish);
      window.addEventListener('resize', () => {
        const cur = parseFloat(getComputedStyle(this.drawerEl).width);
        if (Number.isFinite(cur)) this.setDrawerWidth(cur, false);
      });
    }

    bindUi() {
      this.bindDrawerResize();

      // Auto-collapsing mini player dock
      this.dockEl.addEventListener('pointerenter', () => {
        this.dockHovered = true;
        clearTimeout(this.dockCollapseTimer);
        this.dockEl.classList.remove('is-collapsed');
      });
      this.dockEl.addEventListener('pointerleave', () => {
        this.dockHovered = false;
        this.scheduleDockCollapse(2400);
      });
      document.querySelector('#dock-orb').addEventListener('click', () => {
        if (this.dockEl.classList.contains('is-collapsed')) {
          this.dockPinnedOpen = true;
          this.dockEl.classList.remove('is-collapsed');
        } else {
          this.dockPinnedOpen = false;
          this.dockHovered = false;
          this.dockEl.classList.add('is-collapsed');
        }
      });

      this.autoplayPillEl?.addEventListener('click', async () => {
        if (!this.waitingForAudioGesture) return;
        const ok = await this.audio.unlockDefaultTrack();
        if (ok) {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          this.pushMediaToPreview();
          this.updateAudioUi();
          this.scheduleDockCollapse(3200);
        }
      });

      document.querySelector('#dock-play').addEventListener('click', async () => {
        if (this.waitingForAudioGesture) {
          const ok = await this.audio.unlockDefaultTrack();
          if (ok) {
            this.waitingForAudioGesture = false;
            this.setAutoplayPillVisible(false);
            this.pushMediaToPreview();
            this.updateAudioUi();
            this.scheduleDockCollapse(3200);
          }
          return;
        }
        if (this.audio.mode === 'file') {
          this.audio.togglePlay();
          this.updateAudioUi();
        } else if (this.audio.fileBuffer || this.audio.fileUrl) {
          this.activateMode('file');
        } else {
          document.querySelector('#audio-file-input').click();
        }
      });
      document.querySelector('#dock-mode-file').addEventListener('click', () => this.activateMode('file'));
      document.querySelector('#dock-mode-mic').addEventListener('click', () => this.activateMode('mic'));
      document.querySelector('#dock-mode-capture').addEventListener('click', () => this.activateMode('capture'));
      document.querySelector('#dock-open-hub').addEventListener('click', () => {
        this.setDrawerOpen(!this.drawerEl.classList.contains('is-open'));
      });

      const dockSeek = document.querySelector('#dock-seek');
      dockSeek.addEventListener('pointerdown', () => { this.dockSeeking = true; });
      window.addEventListener('pointerup', () => {
        if (this.dockSeeking) {
          this.dockSeeking = false;
          this.scheduleDockCollapse(2600);
        }
      });
      dockSeek.addEventListener('input', ev => {
        const t = Number(ev.target.value);
        this.audio.seek(t);
        document.querySelector('#dock-time').textContent = `${formatTime(t)} / ${formatTime(this.audio.audioEl.duration)}`;
        this.pushMediaPositionToPreview(performance.now() / 1000, true);
      });

      // Right Sidebar controls
      document.querySelector('#hub-close-btn').addEventListener('click', () => this.setDrawerOpen(false));
      document.querySelector('#hub-theme-btn').addEventListener('click', () => this.toggleTheme());
      document.querySelector('#hub-current-settings-top').addEventListener('click', () => this.switchView('settings'));

      for (const btn of document.querySelectorAll('.hub-nav-btn')) {
        btn.addEventListener('click', () => this.switchView(btn.dataset.nav));
      }

      document.querySelector('#wallpaper-search').addEventListener('input', ev => {
        this.searchFilter = ev.target.value || '';
        this.renderWallpaperList();
      });

      window.addEventListener('keydown', ev => {
        if (ev.key === 'Escape' && this.drawerEl.classList.contains('is-open')) {
          this.setDrawerOpen(false);
        } else if (ev.altKey && (ev.key === 't' || ev.key === 'T')) {
          ev.preventDefault();
          this.toggleTheme();
        }
      });

      // Audio mode buttons inside drawer
      document.querySelector('#mode-demo').addEventListener('click', () => this.activateMode('demo'));
      document.querySelector('#mode-file').addEventListener('click', () => this.activateMode('file'));
      document.querySelector('#mode-capture').addEventListener('click', () => this.activateMode('capture'));
      document.querySelector('#mode-mic').addEventListener('click', () => this.activateMode('mic'));

      // File inputs
      document.querySelector('#audio-file-input').addEventListener('change', ev => {
        const file = ev.target.files?.[0];
        if (file) {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          this.hasLocalLrc = false;
          this.handleAudioFile(file, false);
        }
        ev.target.value = '';
      });
      document.querySelector('#lrc-file-input').addEventListener('change', ev => {
        const file = ev.target.files?.[0];
        if (file) this.handleLrcFile(file);
        ev.target.value = '';
      });

      // Player controls inside drawer
      document.querySelector('#player-toggle').addEventListener('click', () => {
        this.audio.togglePlay();
        this.updateAudioUi();
      });
      document.querySelector('#seek-bar').addEventListener('input', ev => {
        this.audio.seek(Number(ev.target.value));
        this.pushMediaPositionToPreview(performance.now() / 1000, true);
      });
      document.querySelector('#volume-bar').addEventListener('input', ev => {
        this.audio.setVolume(Number(ev.target.value));
      });
      this.audio.audioEl.addEventListener('play', () => {
        this.updateAudioUi();
        this.pushMediaPositionToPreview(performance.now() / 1000, true);
      });
      this.audio.audioEl.addEventListener('pause', () => {
        this.updateAudioUi();
        this.pushMediaPositionToPreview(performance.now() / 1000, true);
      });
      this.audio.audioEl.addEventListener('seeked', () => {
        this.pushMediaPositionToPreview(performance.now() / 1000, true);
      });

      for (const btn of document.querySelectorAll('[data-lyric-offset]')) {
        btn.addEventListener('click', () => {
          const delta = Number(btn.dataset.lyricOffset);
          const cur = Number(this.activeSettings?.lyricsOffsetMs || 0);
          const next = delta === 0 ? 0 : Math.max(-5000, Math.min(5000, cur + delta));
          this.updateSetting('lyricsOffsetMs', next, false);
          this.syncLyricsOffsetUi();
        });
      }

      // Track metadata & lyrics
      const onMetaEdit = () => {
        this.mediaMeta.title = document.querySelector('#meta-title').value;
        this.mediaMeta.artist = document.querySelector('#meta-artist').value;
        this.pushMediaToPreview();
        this.updateDockTrackLabel();
      };
      document.querySelector('#meta-title').addEventListener('input', onMetaEdit);
      document.querySelector('#meta-artist').addEventListener('input', onMetaEdit);
      const proxyInput = document.querySelector('#lyrics-proxy-input');
      if (proxyInput) {
        proxyInput.addEventListener('change', () => {
          this.lyricsProxyUrl = proxyInput.value.trim();
          try {
            if (this.lyricsProxyUrl) localStorage.setItem(PROXY_STORAGE_KEY, this.lyricsProxyUrl);
            else localStorage.removeItem(PROXY_STORAGE_KEY);
          } catch {}
        });
      }
      document.querySelector('#load-lrc-btn').addEventListener('click', () => document.querySelector('#lrc-file-input').click());
      document.querySelector('#fetch-lrclib-btn').addEventListener('click', () => this.fetchLrclibLyrics(false));
      document.querySelector('#clear-lrc-btn').addEventListener('click', () => {
        this.lyricsSearchSeq++;
        this.lyricsText = '';
        this.hasLocalLrc = true;
        this.lyricCandidates = [];
        this.selectedCandidateId = null;
        this.renderLyricCandidates();
        document.querySelector('#lyrics-badge').textContent = '已清空';
        document.querySelector('#lyrics-status').textContent = '已清空当前歌词。';
        this.pushMediaToPreview();
      });

      document.querySelector('#settings-reset').addEventListener('click', () => this.resetActiveSettings());

      for (const btn of document.querySelectorAll('[data-clip]')) {
        btn.addEventListener('click', () => {
          if (!this.loadedDuration) return;
          const mode = btn.dataset.clip;
          document.querySelector('#export-start').value = '0';
          document.querySelector('#export-end').value =
            (mode === 'full' ? this.loadedDuration : Math.min(this.loadedDuration, Number(mode))).toFixed(1);
        });
      }
      document.querySelector('#export-start-btn').addEventListener('click', () => this.startExport());
      document.querySelector('#export-cancel-btn').addEventListener('click', () => this.exportController?.abort());

      // Global drag-and-drop (supports dropping audio + .lrc together)
      const dropOverlay = document.querySelector('#drop-overlay');
      let dragDepth = 0;
      window.addEventListener('dragenter', ev => {
        ev.preventDefault();
        dragDepth++;
        dropOverlay.classList.add('is-visible');
      });
      window.addEventListener('dragover', ev => ev.preventDefault());
      window.addEventListener('dragleave', () => {
        dragDepth = Math.max(0, dragDepth - 1);
        if (dragDepth === 0) dropOverlay.classList.remove('is-visible');
      });
      window.addEventListener('drop', async ev => {
        ev.preventDefault();
        dragDepth = 0;
        dropOverlay.classList.remove('is-visible');
        const files = [...(ev.dataTransfer?.files || [])];
        const lrcFiles = files.filter(f => /\.(lrc|txt)$/i.test(f.name));
        const audioFiles = files.filter(f => f.type.startsWith('audio/') || /\.(mp3|wav|ogg|flac|m4a|aac)$/i.test(f.name));
        if (lrcFiles.length) await this.handleLrcFile(lrcFiles[0]);
        if (audioFiles.length) {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          if (!lrcFiles.length) this.hasLocalLrc = false;
          await this.handleAudioFile(audioFiles[0], lrcFiles.length > 0);
        }
      });
    }
  }

  window.addEventListener('DOMContentLoaded', () => {
    const host = new MuseWebHost();
    window.__museWebInstance = host;
    host.init().catch(err => {
      console.error('[muse-web] init failed:', err);
    });
  });
})();
