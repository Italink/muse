(() => {
  'use strict';

  const DEMO_TRACK = {
    title: '花·云·风',
    artist: 'italink',
    album: 'Summer Breeze',
    cover: '',
    lyrics: ''
  };

  const DESKTOP_ONLY_KEYS = new Set(['audioSource', 'stemPerformance']);
  const STORAGE_PREFIX = 'muse-web:v5:settings:';
  const WIDGET_SETTINGS_PREFIX = 'muse-web:v5:widget-settings:';
  const WIDGET_LAYOUT_PREFIX = 'muse-web:v5:widget-layout:';
  const ACTIVE_WIDGETS_KEY = 'muse-web:v5:active-widgets';
  const THEME_STORAGE_KEY = 'muse-web:v2:theme';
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
          const isDeployed = base === './wallpapers/';
          return {
            wallpapersBase: base,
            widgetsBase: isDeployed ? './widgets/' : '../../widgets/',
            iconUrl: isDeployed ? './assets/muse-icon.png' : '../muse/assets/muse-icon-source.png'
          };
        }
      } catch {
        // Try next candidate
      }
    }
    return {wallpapersBase: './wallpapers/', widgetsBase: './widgets/', iconUrl: './assets/muse-icon.png'};
  }

  function resolveWidgetSizeKeys(manifest, values) {
    const sp = manifest?.sizeProfiles;
    if (sp && sp.selector && sp.profiles) {
      const sel = String(values?.[sp.selector] ?? '');
      const prof = sp.profiles[sel];
      if (prof && prof.width && prof.height) return {wKey: prof.width, hKey: prof.height};
    }
    return {wKey: 'windowWidth', hKey: 'windowHeight'};
  }

  function resolveWidgetSize(manifest, values) {
    const {wKey, hKey} = resolveWidgetSizeKeys(manifest, values);
    const w = Number(values?.[wKey] ?? manifest?.size?.width ?? 360);
    const h = Number(values?.[hKey] ?? manifest?.size?.height ?? 140);
    return {
      width: Math.max(180, Math.min(640, Math.round(Number.isFinite(w) ? w : 360))),
      height: Math.max(64, Math.min(600, Math.round(Number.isFinite(h) ? h : 140))),
      wKey,
      hKey
    };
  }

  const DEFAULT_WIDGET_REL_POS = {
    'io.muse.clock': {relX: 0.74, relY: 0.06},
    'io.muse.media': {relX: 0.04, relY: 0.68},
    'io.muse.spectrum': {relX: 0.32, relY: 0.78}
  };

  class MuseWebHost {
    constructor() {
      this.audio = new window.museWebAudio.MuseWebAudioEngine();
      this.wallpapersBase = './wallpapers/';
      this.widgetsBase = './widgets/';
      this.catalog = [];
      this.widgetCatalog = [];
      this.widgetManifests = new Map();
      this.widgetSettings = new Map();
      this.widgetLayouts = new Map();
      this.activeWidgets = new Map();
      this.selectedWidgetId = null;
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
      this.activeDefaultTrackInfo = null;
      this.activeDefaultTrackUrl = '';
      this.isUsingCustomTrack = false;
      this.defaultTrackLoadSeq = 0;
      this.waitingForAudioGesture = false;
      this.unlockedAtMs = -1e9;
      this.exportController = null;
      this.rafId = 0;
      this.lastFrameTime = 0;
      this.lastMediaPosPush = 0;
      this.dockCollapseTimer = 0;
      this.dockHovered = false;
      this.dockSeeking = false;
      this.dockPinnedOpen = false;
      this.lightTheme = true;
      this.wallpaperSelectSeq = 0;
      this.wallpaperSwitchUntil = 0;
      this.wallpaperAssetCache = new Map();
      this.pendingWidgets = new Set();

      this.stageIframe = document.querySelector('#wallpaper-stage');
      this.widgetsLayerEl = document.querySelector('#widgets-layer');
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
        const saved = localStorage.getItem(THEME_STORAGE_KEY);
        this.lightTheme = saved !== 'dark';
      } catch {
        this.lightTheme = true;
      }
      this.applyTheme(false);
    }

    applyTheme(persist = true) {
      document.documentElement.dataset.theme = this.lightTheme ? 'light' : 'dark';
      const icon = document.querySelector('#hub-theme-icon');
      if (icon) icon.setAttribute('href', this.lightTheme ? '#icon-moon' : '#icon-sun');
      if (persist) {
        try { localStorage.setItem(THEME_STORAGE_KEY, this.lightTheme ? 'light' : 'dark'); } catch {}
      }
      for (const w of this.activeWidgets.values()) {
        if (w.ready) w.bridgeHandle.send({type: 'theme', light: this.lightTheme});
      }
    }

    toggleTheme() {
      this.lightTheme = !this.lightTheme;
      this.applyTheme(true);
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

    shouldUse1080pVideo() {
      const probe = document.createElement('video');
      if (!probe.canPlayType || !probe.canPlayType('video/mp4; codecs="avc1.640028"')) return false;
      const coarse = Boolean(window.matchMedia && window.matchMedia('(pointer: coarse)').matches);
      const uaMobile = /Mobi|Android|iPhone|iPad|iPod/i.test(navigator.userAgent || '');
      const narrow = Math.min(window.innerWidth || 0, window.innerHeight || 0) <= 820;
      if (coarse || uaMobile || narrow) return true;
      const dpr = Math.max(1, window.devicePixelRatio || 1);
      const physMax = Math.max(
        (window.screen?.width || 0) * dpr,
        (window.screen?.height || 0) * dpr,
        (window.innerWidth || 0) * dpr,
        (window.innerHeight || 0) * dpr
      );
      return physMax <= 2048;
    }

    composeInjectedHtml(rawHtmlInput, dirUrl, bridgeId, forcePreserveDrawingBuffer = false, allow1080p = true) {
      let rawHtml = rawHtmlInput;
      const use1080p = !forcePreserveDrawingBuffer && allow1080p && this.shouldUse1080pVideo();
      if (use1080p) {
        rawHtml = rawHtml.replace(
          /src="(assets\/(?:summer-breeze-loop|aurora-loop|state-a-loop|state-b-awakening))\.webm"/gi,
          'src="$1-1080p.mp4" data-fallback-src="$1.webm"'
        );
      }

      // Ensure inline mobile autoplay attributes on wallpaper videos (without autoplaying secondary vid-b)
      if (!forcePreserveDrawingBuffer && allow1080p) {
        rawHtml = rawHtml.replace(/<video\b([^>]*)>/gi, (match, attrs) => {
          const isSecondary = /\bid=["']vid-b["']/i.test(attrs);
          let next = attrs;
          if (!/\bmute/i.test(next)) next += ' muted';
          if (!/\bplaysinline\b/i.test(next)) next += ' playsinline';
          if (!/\bwebkit-playsinline\b/i.test(next)) next += ' webkit-playsinline';
          if (!/\bx5-playsinline\b/i.test(next)) next += ' x5-playsinline';
          if (!/\bdisableremoteplayback\b/i.test(next)) next += ' disableRemotePlayback';
          if (!isSecondary && !/\bautoplay\b/i.test(next)) next += ' autoplay';
          return `<video${next}>`;
        });
      }

      const videoFallbackHook = use1080p
        ? `document.addEventListener('error', function(ev) {
             var el = ev && ev.target;
             if (el && el.tagName === 'VIDEO' && el.dataset && el.dataset.fallbackSrc) {
               var fb = el.dataset.fallbackSrc;
               delete el.dataset.fallbackSrc;
               el.src = fb;
               el.load();
             }
           }, true);`
        : '';

      const mobileVideoHook = (!forcePreserveDrawingBuffer && allow1080p)
        ? `var isDualActive = function(v) {
             var va = document.getElementById('vid-a');
             var vb = document.getElementById('vid-b');
             if (!va || !vb) return true;
             if (vb.classList.contains('is-active')) return v === vb;
             return v === va;
           };
           var kickEl = function(v) {
             if (!v || v.tagName !== 'VIDEO' || document.hidden) return;
             if (!isDualActive(v)) {
               if (!v.paused) { try { v.pause(); } catch(e) {} }
               return;
             }
             v.muted = true;
             v.defaultMuted = true;
             v.playsInline = true;
             if (v.paused && !v.error && v.readyState >= 2) {
               try { var p = v.play(); if (p && p.catch) p.catch(function(){}); } catch(e) {}
             }
           };
           document.addEventListener('loadeddata', function(ev) { kickEl(ev && ev.target); }, true);
           document.addEventListener('canplay', function(ev) { kickEl(ev && ev.target); }, true);
           document.addEventListener('seeked', function(ev) {
             var v = ev && ev.target;
             if (v && v.tagName === 'VIDEO' && (v.classList.contains('is-active') || v.classList.contains('is-ready'))) {
               kickEl(v);
             }
           }, true);
           document.addEventListener('pause', function(ev) {
             var v = ev && ev.target;
             if (!v || v.tagName !== 'VIDEO' || v.ended || document.hidden) return;
             if ((v.classList.contains('is-active') || v.classList.contains('is-ready')) && isDualActive(v)) {
               setTimeout(function() {
                 if ((v.classList.contains('is-active') || v.classList.contains('is-ready')) && isDualActive(v)) {
                   kickEl(v);
                 }
               }, 140);
             }
           }, true);`
        : '';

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
          ${videoFallbackHook}
          ${mobileVideoHook}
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

    async fetchWallpaperAssets(slug) {
      if (this.wallpaperAssetCache.has(slug)) return this.wallpaperAssetCache.get(slug);
      const dirUrl = new URL(`${this.wallpapersBase}${slug}/`, window.location.href).href;
      const [manifestRes, htmlRes] = await Promise.all([
        fetch(`${dirUrl}wallpaper.json`),
        fetch(`${dirUrl}index.html`)
      ]);
      if (!manifestRes.ok) throw new Error(`Failed to fetch manifest for ${slug}`);
      if (!htmlRes.ok) throw new Error(`Failed to fetch entry for ${slug}`);
      const [manifest, rawHtml] = await Promise.all([manifestRes.json(), htmlRes.text()]);
      const bundle = {manifest, rawHtml, dirUrl};
      this.wallpaperAssetCache.set(slug, bundle);
      return bundle;
    }

    prefetchWallpaperAssets() {
      for (const pkg of this.catalog) {
        if (!this.wallpaperAssetCache.has(pkg.slug)) {
          this.fetchWallpaperAssets(pkg.slug).catch(() => {});
        }
      }
    }

    async buildInjectedHtml(slug, bridgeId, forcePreserveDrawingBuffer = false, baseRoot = null) {
      if (!baseRoot && this.wallpaperAssetCache.has(slug)) {
        const cached = this.wallpaperAssetCache.get(slug);
        return this.composeInjectedHtml(cached.rawHtml, cached.dirUrl, bridgeId, forcePreserveDrawingBuffer, true);
      }
      const root = baseRoot || this.wallpapersBase;
      const dirUrl = new URL(`${root}${slug}/`, window.location.href).href;
      const entryUrl = `${dirUrl}index.html`;
      const res = await fetch(entryUrl);
      if (!res.ok) throw new Error(`Failed to fetch package entry: ${entryUrl}`);
      const rawHtml = await res.text();
      return this.composeInjectedHtml(rawHtml, dirUrl, bridgeId, forcePreserveDrawingBuffer, !baseRoot);
    }

    async init() {
      const [roots, catRes] = await Promise.all([
        resolveAssetRoots(),
        fetch('./catalog.json')
      ]);
      this.wallpapersBase = roots.wallpapersBase;
      this.widgetsBase = roots.widgetsBase;
      document.querySelector('#dock-logo').src = roots.iconUrl;
      document.querySelector('#hub-logo').src = roots.iconUrl;
      const fav = document.querySelector('#favicon');
      if (fav) fav.href = roots.iconUrl;

      const catData = await catRes.json();
      this.catalog = catData.wallpapers || [];
      this.widgetCatalog = catData.widgets || [];
      await this.initLyricsProxy(catData.lyricsProxy || '');

      document.querySelector('#export-engine-badge').textContent =
        window.museWebExporter.supportsWebCodecs() ? 'WebCodecs MP4' : 'MediaRecorder';

      this.syncMetadataInputs();
      this.renderWallpaperList();
      this.renderWidgetList();

      const params = new URLSearchParams(window.location.search);
      if (params.get('hub') !== '0') {
        this.setDrawerOpen(true, 'wallpapers');
      } else {
        this.setDrawerOpen(false);
      }

      const queryWall = params.get('wallpaper');
      const initial = this.catalog.find(w => w.id === queryWall || w.slug === queryWall)
        || this.catalog.find(w => w.id === catData.defaultWallpaper)
        || this.catalog[0];

      this.defaultTrackInfo = catData.defaultTrack || null;
      this.startLoop();

      // Mount active wallpaper immediately; restore widgets and default audio concurrently without blocking first paint
      if (initial) await this.selectWallpaper(initial.id);
      this.updateAudioUi();
      // Prefetch all wallpaper manifests & HTML so subsequent switches stay synchronous inside tap gesture
      this.prefetchWallpaperAssets();

      const bgTasks = [this.restoreSavedWidgets()];
      const initialTrack = initial?.defaultTrack || this.defaultTrackInfo;
      if (initialTrack?.url) {
        bgTasks.push(this.loadDefaultTrack(initialTrack));
      }
      await Promise.allSettled(bgTasks);
      if (!this.waitingForAudioGesture) {
        this.scheduleDockCollapse(3600);
      }
    }

    async loadDefaultTrack(trackInfo, options = {}) {
      if (!trackInfo?.url) return;
      const seq = ++this.defaultTrackLoadSeq;
      this.activeDefaultTrackInfo = trackInfo;
      this.activeDefaultTrackUrl = trackInfo.url;
      const status = document.querySelector('#audio-status');
      const licenseTag = trackInfo.license || trackInfo.album || 'CC BY 4.0';
      try {
        const {meta, duration, autoplayBlocked} = await this.audio.loadUrlTrack(trackInfo.url, trackInfo, options);
        if (seq !== this.defaultTrackLoadSeq) return;
        this.loadedDuration = duration;
        this.mediaMeta = meta;
        this.lyricsText = '';
        this.hasLocalLrc = false;
        this.lyricCandidates = [];
        this.selectedCandidateId = null;
        this.renderLyricCandidates();

        if (trackInfo.lyricsUrl) {
          try {
            const lr = await fetch(trackInfo.lyricsUrl);
            if (lr.ok) {
              const lrc = await lr.text();
              if (lrc && lrc.includes('[')) {
                this.lyricsText = lrc;
                this.hasLocalLrc = true;
              }
            }
          } catch {}
        }
        if (seq !== this.defaultTrackLoadSeq) return;

        document.querySelector('#player-filename').textContent = `${meta.title} — ${meta.artist} (${licenseTag})`;
        const defaultEnd = Math.min(duration || 15, 15);
        document.querySelector('#export-start').value = '0';
        document.querySelector('#export-end').value = defaultEnd.toFixed(1);
        this.syncMetadataInputs();
        document.querySelector('#lyrics-badge').textContent = this.lyricsText ? '内置同步歌词' : '壁纸专属曲';
        document.querySelector('#lyrics-status').textContent = trackInfo.credit || `${meta.title} — ${meta.artist} (${licenseTag})`;

        if (autoplayBlocked) {
          this.waitingForAudioGesture = true;
          this.bindAutoplayUnlock();
          this.setAutoplayPillVisible(true);
          status.textContent = `壁纸专属曲已就绪：${meta.title} — ${meta.artist}（${licenseTag}），点击页面任意位置或播放键即可开始播放。`;
          clearTimeout(this.dockCollapseTimer);
          this.dockEl.classList.remove('is-collapsed');
        } else if (options.stayPaused) {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          status.textContent = `已切换至壁纸专属曲（已暂停）：${meta.title} — ${meta.artist}（${licenseTag}）`;
        } else {
          this.waitingForAudioGesture = false;
          this.setAutoplayPillVisible(false);
          const durText = duration > 0 ? ` · ${formatTime(duration)}` : '';
          status.textContent = `正在播放壁纸专属曲：${meta.title} — ${meta.artist}（${licenseTag}${durText}）`;
        }
        this.pushMediaToPreview();
        this.updateAudioUi();
      } catch {
        if (seq !== this.defaultTrackLoadSeq) return;
        this.waitingForAudioGesture = false;
        this.setAutoplayPillVisible(false);
        status.textContent = '当前使用内置合成律动演示；拖入本地音频可播放并分析频谱。';
      }
    }

    releaseIframeMedia(iframe) {
      try {
        const doc = iframe?.contentDocument;
        if (!doc) return;
        for (const v of doc.querySelectorAll('video')) {
          try {
            v.pause();
            v.removeAttribute('src');
            v.load();
          } catch {}
        }
        for (const c of doc.querySelectorAll('canvas')) {
          try {
            const gl = c.getContext('webgl2') || c.getContext('webgl');
            gl?.getExtension('WEBGL_lose_context')?.loseContext();
          } catch {}
        }
      } catch {}
    }

    kickWallpaperVideos() {
      if (document.hidden || this.activeSettings?.videoMotion === false) return;
      try {
        const doc = this.stageIframe?.contentDocument;
        if (!doc) return;
        const vidA = doc.querySelector('#vid-a');
        const vidB = doc.querySelector('#vid-b');
        if (vidA && vidB) {
          // Dual-state wallpaper (itachi-night): only keep the active clip playing so the inactive clip
          // never steals the mobile hardware decoder or OS media focus during state transitions.
          const active = vidB.classList.contains('is-active') ? vidB : vidA;
          const inactive = active === vidB ? vidA : vidB;
          if (!inactive.paused) {
            try { inactive.pause(); } catch {}
          }
          if (!active.error) {
            active.muted = true;
            active.defaultMuted = true;
            active.playsInline = true;
            if (active.ended) {
              if (active === vidA && !active.loop && vidB.readyState >= 2) {
                active.dispatchEvent(new Event('ended'));
              } else if (active === vidB) {
                active.dispatchEvent(new Event('ended'));
              } else {
                try { active.currentTime = 0; } catch {}
                if (active.readyState >= 2) active.play().catch(() => {});
              }
            } else if (active.paused && active.readyState >= 2) {
              active.play().catch(() => {});
            }
          }
          return;
        }
        const vids = doc.querySelectorAll('video');
        for (const v of vids) {
          if (v.error) continue;
          v.muted = true;
          v.defaultMuted = true;
          v.playsInline = true;
          if (v.ended || (Number.isFinite(v.duration) && v.duration > 0 && v.currentTime >= v.duration - 0.05)) {
            if (v.loop) {
              try { v.currentTime = 0; } catch {}
            }
          }
          if (v.paused && v.readyState >= 2) {
            v.play().catch(() => {});
          }
        }
      } catch {}
    }

    bindAutoplayUnlock() {
      if (this._unlockBound) return;
      this._unlockBound = true;
      const onGesture = async () => {
        this.kickWallpaperVideos();
        if (!this.waitingForAudioGesture) {
          cleanup();
          return;
        }
        const ok = await this.audio.unlockDefaultTrack();
        if (ok) {
          this.waitingForAudioGesture = false;
          this.unlockedAtMs = performance.now();
          this.setAutoplayPillVisible(false);
          cleanup();
          const dur = this.audio.getDuration() || this.loadedDuration;
          if (dur > 0) this.loadedDuration = dur;
          const activeTrack = this.activeDefaultTrackInfo || this.defaultTrackInfo;
          const lic = activeTrack?.license || activeTrack?.album || 'CC BY 4.0';
          document.querySelector('#audio-status').textContent =
            `正在播放壁纸专属曲：${this.mediaMeta.title} — ${this.mediaMeta.artist}（${lic} · ${formatTime(this.loadedDuration)}）`;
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
      const isInitialMount = !this.activePackage;
      const seq = ++this.wallpaperSelectSeq;
      const nextTrack = pkg.defaultTrack || this.defaultTrackInfo;
      const shouldSwitchDefaultTrack = !isInitialMount
        && !this.isUsingCustomTrack
        && (this.audio.mode === 'file' || this.audio.mode === 'demo')
        && Boolean(nextTrack?.url)
        && nextTrack.url !== this.activeDefaultTrackUrl;
      const wasPlayingBeforeSwitch = this.audio.mode === 'file' && !this.audio.userPaused && !this.waitingForAudioGesture;
      const wasPausedBeforeSwitch = this.audio.mode === 'file' && this.audio.userPaused;
      const keepAudioPlaying = wasPlayingBeforeSwitch && !shouldSwitchDefaultTrack;
      this.wallpaperSwitchUntil = performance.now() + 3500;
      if (keepAudioPlaying) {
        this.audio.ensurePlayingIfExpected();
      }
      this.activePackage = pkg;
      this.previewReady = false;
      if (this.previewBridge) {
        this.previewBridge.dispose();
        this.previewBridge = null;
      }

      if (shouldSwitchDefaultTrack) {
        this.loadDefaultTrack(nextTrack, {
          autoPlay: wasPlayingBeforeSwitch,
          stayPaused: wasPausedBeforeSwitch
        });
      }

      const bridgeHandle = this.createIframeBridge(msg => {
        if (seq !== this.wallpaperSelectSeq) return;
        if (msg?.type === 'ready') {
          this.previewReady = true;
          bridgeHandle.send({type: 'settings', version: 1, values: this.activeSettings});
          this.pushMediaToPreview();
          // Immediately arm realtime frame clock so wallpapers with allowRealtimeVideo never stall video autoplay
          bridgeHandle.send({
            type: 'frame',
            version: 1,
            mode: 'realtime',
            timestamp: performance.now() / 1000,
            delta: 1 / 60
          });
          if (keepAudioPlaying) {
            this.audio.ensurePlayingIfExpected();
          }
          this.kickWallpaperVideos();
          setTimeout(() => {
            if (seq === this.wallpaperSelectSeq) this.kickWallpaperVideos();
          }, 160);
        }
      });
      this.previewBridge = bridgeHandle;

      const mountBundle = bundle => {
        if (seq !== this.wallpaperSelectSeq) {
          bridgeHandle.dispose();
          return;
        }
        this.activeManifest = bundle.manifest;
        this.activeSettings = this.loadSavedSettings(this.activeManifest);
        this.audio.configureFromWallpaperSettings(this.activeSettings);
        const html = this.composeInjectedHtml(bundle.rawHtml, bundle.dirUrl, bridgeHandle.id, false, true);

        // Explicitly release old iframe hardware video decoders and WebGL contexts before mounting new wallpaper
        this.releaseIframeMedia(this.stageIframe);

        this.stageIframe.onload = () => {
          if (seq !== this.wallpaperSelectSeq) return;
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
          if (keepAudioPlaying) {
            this.audio.ensurePlayingIfExpected();
          }
          this.kickWallpaperVideos();
          setTimeout(() => {
            if (seq !== this.wallpaperSelectSeq) return;
            if (keepAudioPlaying) this.audio.ensurePlayingIfExpected();
            this.kickWallpaperVideos();
          }, 220);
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
      };

      // When prefetched, mount synchronously inside the user tap gesture so mobile autoplay never expires
      if (this.wallpaperAssetCache.has(pkg.slug)) {
        mountBundle(this.wallpaperAssetCache.get(pkg.slug));
        return;
      }
      const bundle = await this.fetchWallpaperAssets(pkg.slug);
      mountBundle(bundle);
    }

    syncLyricsOffsetUi() {
      const val = Number(this.activeSettings?.lyricsOffsetMs || 0);
      const el = document.querySelector('#lyrics-offset-val');
      if (el) el.textContent = `${val > 0 ? '+' : ''}${Math.round(val)} ms`;
    }

    pushMediaToPreview() {
      const msg = {
        type: 'media',
        version: 1,
        title: this.mediaMeta.title || '',
        artist: this.mediaMeta.artist || '',
        album: this.mediaMeta.album || '',
        cover: this.mediaMeta.cover || '',
        lyrics: this.lyricsText || ''
      };
      if (this.previewBridge && this.previewReady) {
        this.previewBridge.send(msg);
      }
      for (const w of this.activeWidgets.values()) {
        if (w.ready && w.manifest?.media !== false) w.bridgeHandle.send(msg);
      }
      this.pushMediaPositionToPreview(performance.now() / 1000, true);
    }

    pushMediaPositionToPreview(nowSec, force = false) {
      if (!force && nowSec - this.lastMediaPosPush < 0.12) return;
      this.lastMediaPosPush = nowSec;
      let msg = null;
      if (this.audio.mode === 'file') {
        msg = {
          type: 'mediaPosition',
          version: 1,
          position: this.audio.getCurrentTime(),
          duration: this.audio.getDuration(),
          playing: this.audio.isPlaying(),
          rate: this.audio.getPlaybackRate()
        };
      } else if (this.audio.mode === 'demo') {
        const cycle = 27.5;
        msg = {
          type: 'mediaPosition',
          version: 1,
          position: nowSec % cycle,
          duration: cycle,
          playing: true,
          rate: 1
        };
      }
      if (!msg) return;
      if (this.previewBridge && this.previewReady) {
        this.previewBridge.send(msg);
      }
      for (const w of this.activeWidgets.values()) {
        if (w.ready && w.manifest?.media !== false) w.bridgeHandle.send(msg);
      }
    }

    startLoop() {
      const seekBar = document.querySelector('#seek-bar');
      const dockSeek = document.querySelector('#dock-seek');
      const timeCurrent = document.querySelector('#time-current');
      const timeTotal = document.querySelector('#time-total');
      const dockTime = document.querySelector('#dock-time');
      let lastUiSync = 0;
      let lastVideoKick = 0;
      let lastWidgetTime = 0;
      const isMobile = Boolean(
        (window.matchMedia && window.matchMedia('(pointer: coarse)').matches)
        || /Mobi|Android|iPhone|iPad|iPod/i.test(navigator.userAgent || '')
      );

      const tick = nowMs => {
        this.rafId = requestAnimationFrame(tick);
        const nowSec = nowMs / 1000;
        const configuredFps = Number(this.activeSettings?.frameRate);
        const limitFps = Number.isFinite(configuredFps) && configuredFps > 0
          ? configuredFps
          : (isMobile ? 60 : 0);
        if (limitFps > 0 && this.lastFrameTime) {
          const minStep = (1 / limitFps) - 0.002;
          if ((nowSec - this.lastFrameTime) < minStep) return;
        }
        const delta = this.lastFrameTime ? Math.min(0.1, Math.max(0.001, nowSec - this.lastFrameTime)) : 1 / 60;
        this.lastFrameTime = nowSec;

        const hasAnySurface = (this.previewBridge && this.previewReady) || this.activeWidgets.size > 0;
        if (hasAnySurface) {
          const audioMsg = this.audio.sampleFrame(nowSec);
          const frameMsg = {
            type: 'frame',
            version: 1,
            mode: 'realtime',
            timestamp: nowSec,
            delta
          };
          if (this.previewBridge && this.previewReady) {
            if (audioMsg && audioMsg.fresh !== false) this.previewBridge.send(audioMsg);
            this.previewBridge.send(frameMsg);
          }
          if (this.activeWidgets.size > 0 && (!lastWidgetTime || (nowSec - lastWidgetTime) >= (1 / 60 - 0.002))) {
            const widgetDelta = lastWidgetTime ? Math.min(0.1, Math.max(0.001, nowSec - lastWidgetTime)) : 1 / 60;
            lastWidgetTime = nowSec;
            const widgetFrameMsg = {
              type: 'frame',
              version: 1,
              mode: 'realtime',
              timestamp: nowSec,
              delta: widgetDelta
            };
            for (const w of this.activeWidgets.values()) {
              if (!w.ready) continue;
              if (audioMsg && audioMsg.fresh !== false) w.bridgeHandle.send(audioMsg);
              w.bridgeHandle.send(widgetFrameMsg);
            }
          }
          this.pushMediaPositionToPreview(nowSec, false);
        }

        if (nowSec - lastVideoKick >= 1.5 && !document.hidden) {
          lastVideoKick = nowSec;
          this.kickWallpaperVideos();
        }
        const dur = this.audio.getDuration();
        if (nowSec - lastUiSync >= 0.25 && this.audio.mode === 'file' && dur > 0) {
          lastUiSync = nowSec;
          const cur = this.audio.getCurrentTime();
          if (document.activeElement !== seekBar) {
            seekBar.max = dur.toFixed(1);
            seekBar.value = cur.toFixed(1);
          }
          if (!this.dockSeeking && document.activeElement !== dockSeek) {
            dockSeek.max = dur.toFixed(1);
            dockSeek.value = cur.toFixed(1);
            const pct = dur > 0 ? Math.max(0, Math.min(100, (cur / dur) * 100)) : 0;
            dockSeek.style.setProperty('--seek-pct', `${pct.toFixed(2)}%`);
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
          if (active) {
            this.switchView('settings');
          } else {
            this.selectWallpaper(pkg.id);
            if (window.innerWidth <= 640) this.setDrawerOpen(false);
          }
        });
        list.appendChild(tile);
      }
    }

    renderSettingsPanel() {
      const root = document.querySelector('#settings-root');
      if (!this.activeManifest) {
        root.innerHTML = '';
        return;
      }
      this.renderSettingsTreeInto(this.activeManifest, this.activeSettings, root, (k, v, rerender) => {
        this.updateSetting(k, v, rerender);
      }, DESKTOP_ONLY_KEYS);
    }

    renderSettingsTreeInto(manifest, values, root, onUpdate, skipKeys = null) {
      root.innerHTML = '';
      if (!manifest) return;
      const schema = (manifest.settings || []).filter(s => !skipKeys || !skipKeys.has(s.key));
      const {roots} = planSettingsTree(schema);

      const groups = new Map();
      for (const node of roots) {
        const groupName = node.setting.group || '常规';
        if (!groups.has(groupName)) groups.set(groupName, []);
        groups.get(groupName).push(node);
      }

      const renderNode = (node, container, isChild) => {
        const s = node.setting;
        if (!isVisibleWhen(s, values)) return;

        const wrap = document.createElement('div');
        wrap.className = 'setting-item' + (isChild ? ' is-child' : '');

        if (s.type === 'boolean') {
          const row = document.createElement('label');
          row.className = 'toggle-row';
          const label = document.createElement('span');
          label.textContent = s.label || s.key;
          const input = document.createElement('input');
          input.type = 'checkbox';
          input.checked = Boolean(values[s.key]);
          input.addEventListener('change', () => onUpdate(s.key, input.checked, true));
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
            option.selected = String(values[s.key]) === String(opt.value);
            select.appendChild(option);
          }
          select.addEventListener('change', () => {
            const matched = (s.options || []).find(o => String(o.value) === select.value);
            onUpdate(s.key, matched ? matched.value : select.value, true);
          });
          wrap.append(head, select);
        } else if (s.type === 'font') {
          const head = document.createElement('div');
          head.className = 'setting-head';
          head.textContent = s.label || s.key;
          const select = document.createElement('select');
          select.className = 'select-input';
          const current = String(values[s.key] ?? s.default ?? '');
          const seen = new Set();
          const presets = Array.isArray(s.options) && s.options.length ? s.options : [{value: '', label: '默认字体'}];
          for (const opt of presets) {
            const val = String(opt.value ?? '');
            if (seen.has(val)) continue;
            seen.add(val);
            const option = document.createElement('option');
            option.value = val;
            option.textContent = opt.label || val || '默认字体';
            option.selected = current === val;
            select.appendChild(option);
          }
          const webFonts = [
            'Noto Serif SC', 'Noto Sans SC', 'Source Han Serif SC', 'Microsoft YaHei',
            'Microsoft YaHei UI Light', 'KaiTi', 'FangSong', 'SimSun', 'PingFang SC',
            'Songti SC', 'Bahnschrift Condensed', 'Segoe UI Light', 'Georgia', 'Times New Roman', 'Consolas'
          ];
          const group = document.createElement('optgroup');
          group.label = '常用系统字体';
          for (const name of webFonts) {
            if (seen.has(name)) continue;
            seen.add(name);
            const option = document.createElement('option');
            option.value = name;
            option.textContent = name;
            option.selected = current === name;
            group.appendChild(option);
          }
          select.appendChild(group);
          if (current && !seen.has(current)) {
            const extra = document.createElement('option');
            extra.value = current;
            extra.textContent = current;
            extra.selected = true;
            select.appendChild(extra);
          }
          select.addEventListener('change', () => onUpdate(s.key, select.value, false));
          wrap.append(head, select);
        } else if (s.type === 'color') {
          const head = document.createElement('div');
          head.className = 'setting-head';
          head.textContent = s.label || s.key;
          const row = document.createElement('div');
          row.className = 'color-row';
          const picker = document.createElement('input');
          picker.type = 'color';
          picker.value = String(values[s.key] || s.default || '#32c3d8');
          const code = document.createElement('span');
          code.className = 'setting-val';
          code.textContent = picker.value.toUpperCase();
          picker.addEventListener('input', () => {
            code.textContent = picker.value.toUpperCase();
            onUpdate(s.key, picker.value, false);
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
          const curVal = Number(values[s.key] ?? s.default ?? 0);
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
            onUpdate(s.key, next, false);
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

    async ensureWidgetManifest(pkg) {
      if (this.widgetManifests.has(pkg.id)) return this.widgetManifests.get(pkg.id);
      const res = await fetch(`${this.widgetsBase}${pkg.slug}/widget.json`);
      const manifest = await res.json();
      this.widgetManifests.set(pkg.id, manifest);
      return manifest;
    }

    loadSavedWidgetSettings(manifest) {
      if (this.widgetSettings.has(manifest.id)) return this.widgetSettings.get(manifest.id);
      const defaults = {};
      for (const item of manifest.settings || []) defaults[item.key] = item.default;
      try {
        const raw = localStorage.getItem(WIDGET_SETTINGS_PREFIX + manifest.id);
        if (raw) {
          const parsed = JSON.parse(raw);
          for (const item of manifest.settings || []) {
            if (Object.prototype.hasOwnProperty.call(parsed, item.key)) defaults[item.key] = parsed[item.key];
          }
        }
      } catch {}
      this.widgetSettings.set(manifest.id, defaults);
      return defaults;
    }

    saveWidgetSettings(id) {
      const vals = this.widgetSettings.get(id);
      if (!vals) return;
      try { localStorage.setItem(WIDGET_SETTINGS_PREFIX + id, JSON.stringify(vals)); } catch {}
    }

    loadSavedWidgetLayout(id) {
      if (this.widgetLayouts.has(id)) return this.widgetLayouts.get(id);
      const fallback = DEFAULT_WIDGET_REL_POS[id] || {relX: 0.35, relY: 0.35};
      let layout = {...fallback};
      try {
        const raw = localStorage.getItem(WIDGET_LAYOUT_PREFIX + id);
        if (raw) {
          const parsed = JSON.parse(raw);
          if (Number.isFinite(parsed.relX) && Number.isFinite(parsed.relY)) {
            layout = {relX: Math.max(0, Math.min(0.95, parsed.relX)), relY: Math.max(0, Math.min(0.95, parsed.relY))};
          }
        }
      } catch {}
      this.widgetLayouts.set(id, layout);
      return layout;
    }

    saveWidgetLayout(id) {
      const layout = this.widgetLayouts.get(id);
      if (!layout) return;
      try { localStorage.setItem(WIDGET_LAYOUT_PREFIX + id, JSON.stringify(layout)); } catch {}
    }

    saveActiveWidgetIds() {
      try { localStorage.setItem(ACTIVE_WIDGETS_KEY, JSON.stringify([...this.activeWidgets.keys()])); } catch {}
    }

    async restoreSavedWidgets() {
      let saved = [];
      try {
        const raw = localStorage.getItem(ACTIVE_WIDGETS_KEY);
        if (raw) saved = JSON.parse(raw);
      } catch {}
      if (!Array.isArray(saved)) return;
      for (const id of saved) {
        if (this.widgetCatalog.some(w => w.id === id)) {
          await this.setWidgetEnabled(id, true, false);
        }
      }
      this.renderWidgetList();
    }

    applyWidgetBoxGeometry(id) {
      const entry = this.activeWidgets.get(id);
      if (!entry) return;
      const values = this.widgetSettings.get(id) || {};
      const {width, height} = resolveWidgetSize(entry.manifest, values);
      const layout = this.loadSavedWidgetLayout(id);
      const vw = Math.max(320, window.innerWidth);
      const vh = Math.max(240, window.innerHeight);
      const x = Math.round(Math.max(0, Math.min(vw - Math.min(width, vw), layout.relX * vw)));
      const y = Math.round(Math.max(0, Math.min(vh - Math.min(height, vh), layout.relY * vh)));
      entry.boxEl.style.left = `${x}px`;
      entry.boxEl.style.top = `${y}px`;
      entry.boxEl.style.width = `${width}px`;
      entry.boxEl.style.height = `${height}px`;
      entry.boxEl.classList.toggle('chrome-below', y < 44);
    }

    async setWidgetEnabled(id, enabled, persist = true) {
      const pkg = this.widgetCatalog.find(w => w.id === id);
      if (!pkg) return;

      if (!enabled) {
        this.pendingWidgets.delete(id);
        const existing = this.activeWidgets.get(id);
        if (existing) {
          this.releaseIframeMedia(existing.iframe);
          existing.bridgeHandle.dispose();
          existing.boxEl.remove();
          this.activeWidgets.delete(id);
        }
        if (persist) this.saveActiveWidgetIds();
        this.renderWidgetList();
        return;
      }

      if (this.activeWidgets.has(id) || this.pendingWidgets.has(id)) return;
      this.pendingWidgets.add(id);
      let manifest;
      try {
        manifest = await this.ensureWidgetManifest(pkg);
      } finally {
        if (!this.pendingWidgets.has(id)) return;
      }
      this.pendingWidgets.delete(id);
      if (this.activeWidgets.has(id)) return;
      const values = this.loadSavedWidgetSettings(manifest);

      const boxEl = document.createElement('div');
      boxEl.className = 'widget-host-box';
      boxEl.dataset.widgetId = id;
      boxEl.innerHTML = `
        <div class="widget-host-chrome">
          <span class="widget-host-chrome-name">${pkg.name}</span>
          <button class="widget-chrome-btn" data-w-act="settings" type="button" title="挂件参数"><svg class="icon"><use href="#icon-sliders"/></svg></button>
          <button class="widget-chrome-btn" data-w-act="close" type="button" title="关闭挂件"><svg class="icon"><use href="#icon-close"/></svg></button>
        </div>
        <div class="widget-host-drag-layer" title="拖拽移动位置"></div>
        <div class="widget-host-resize" title="拖拽调整尺寸"></div>
      `;

      const iframe = document.createElement('iframe');
      iframe.className = 'widget-host-iframe';
      iframe.setAttribute('allowtransparency', 'true');
      iframe.setAttribute('title', pkg.name);
      boxEl.prepend(iframe);

      const entry = {pkg, manifest, boxEl, iframe, bridgeHandle: null, ready: false};
      const bridgeHandle = this.createIframeBridge(msg => {
        if (msg?.type === 'ready') {
          entry.ready = true;
          bridgeHandle.send({type: 'viewport', version: 1, renderPadding: 0});
          bridgeHandle.send({type: 'theme', light: this.lightTheme});
          bridgeHandle.send({type: 'settings', version: 1, values: this.widgetSettings.get(id) || values});
          if (manifest.media !== false) {
            bridgeHandle.send({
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
        }
      });
      entry.bridgeHandle = bridgeHandle;
      this.activeWidgets.set(id, entry);
      this.widgetsLayerEl.appendChild(boxEl);
      this.applyWidgetBoxGeometry(id);

      const html = await this.buildInjectedHtml(pkg.slug, bridgeHandle.id, false, this.widgetsBase);
      iframe.srcdoc = html;

      this.bindWidgetInteractions(id, entry);
      if (persist) this.saveActiveWidgetIds();
      this.renderWidgetList();
    }

    bindWidgetInteractions(id, entry) {
      const {boxEl} = entry;
      const dragLayer = boxEl.querySelector('.widget-host-drag-layer');
      const resizeHandle = boxEl.querySelector('.widget-host-resize');
      const chromeEl = boxEl.querySelector('.widget-host-chrome');

      let hoverLeaveTimer = 0;
      const enterHover = () => {
        if (hoverLeaveTimer) {
          clearTimeout(hoverLeaveTimer);
          hoverLeaveTimer = 0;
        }
        boxEl.classList.add('is-hovered');
      };
      const leaveHover = () => {
        if (hoverLeaveTimer) clearTimeout(hoverLeaveTimer);
        hoverLeaveTimer = window.setTimeout(() => {
          hoverLeaveTimer = 0;
          boxEl.classList.remove('is-hovered');
        }, 220);
      };
      boxEl.addEventListener('pointerenter', enterHover);
      boxEl.addEventListener('pointerleave', leaveHover);
      chromeEl.addEventListener('pointerenter', enterHover);
      chromeEl.addEventListener('pointerleave', leaveHover);

      boxEl.querySelector('[data-w-act="settings"]').addEventListener('click', ev => {
        ev.stopPropagation();
        this.openWidgetSettings(id);
        this.setDrawerOpen(true, 'widgets');
      });
      boxEl.querySelector('[data-w-act="close"]').addEventListener('click', ev => {
        ev.stopPropagation();
        this.setWidgetEnabled(id, false, true);
      });

      let dragging = false;
      let startX = 0, startY = 0, origLeft = 0, origTop = 0;
      dragLayer.addEventListener('pointerdown', ev => {
        if (ev.button !== 0) return;
        ev.preventDefault();
        dragging = true;
        boxEl.classList.add('is-dragging');
        startX = ev.clientX;
        startY = ev.clientY;
        origLeft = parseFloat(boxEl.style.left) || 0;
        origTop = parseFloat(boxEl.style.top) || 0;
        dragLayer.setPointerCapture?.(ev.pointerId);
      });
      dragLayer.addEventListener('pointermove', ev => {
        if (!dragging) return;
        const vw = Math.max(320, window.innerWidth);
        const vh = Math.max(240, window.innerHeight);
        const w = boxEl.offsetWidth;
        const h = boxEl.offsetHeight;
        const nx = Math.max(-w * 0.4, Math.min(vw - w * 0.6, origLeft + (ev.clientX - startX)));
        const ny = Math.max(0, Math.min(vh - h * 0.5, origTop + (ev.clientY - startY)));
        boxEl.style.left = `${Math.round(nx)}px`;
        boxEl.style.top = `${Math.round(ny)}px`;
        boxEl.classList.toggle('chrome-below', ny < 44);
      });
      const finishDrag = () => {
        if (!dragging) return;
        dragging = false;
        boxEl.classList.remove('is-dragging');
        const vw = Math.max(320, window.innerWidth);
        const vh = Math.max(240, window.innerHeight);
        const layout = this.loadSavedWidgetLayout(id);
        layout.relX = Math.max(0, Math.min(0.95, (parseFloat(boxEl.style.left) || 0) / vw));
        layout.relY = Math.max(0, Math.min(0.95, (parseFloat(boxEl.style.top) || 0) / vh));
        this.saveWidgetLayout(id);
      };
      dragLayer.addEventListener('pointerup', finishDrag);
      dragLayer.addEventListener('pointercancel', finishDrag);

      let resizing = false;
      let rStartX = 0, rStartY = 0, origW = 0, origH = 0;
      resizeHandle.addEventListener('pointerdown', ev => {
        if (ev.button !== 0) return;
        ev.preventDefault();
        ev.stopPropagation();
        resizing = true;
        boxEl.classList.add('is-resizing');
        rStartX = ev.clientX;
        rStartY = ev.clientY;
        origW = boxEl.offsetWidth;
        origH = boxEl.offsetHeight;
        resizeHandle.setPointerCapture?.(ev.pointerId);
      });
      resizeHandle.addEventListener('pointermove', ev => {
        if (!resizing) return;
        const nextW = Math.max(180, Math.min(640, Math.round((origW + (ev.clientX - rStartX)) / 2) * 2));
        const nextH = Math.max(64, Math.min(600, Math.round((origH + (ev.clientY - rStartY)) / 2) * 2));
        boxEl.style.width = `${nextW}px`;
        boxEl.style.height = `${nextH}px`;
      });
      const finishResize = () => {
        if (!resizing) return;
        resizing = false;
        boxEl.classList.remove('is-resizing');
        const values = this.widgetSettings.get(id);
        if (!values) return;
        const {wKey, hKey} = resolveWidgetSizeKeys(entry.manifest, values);
        const nextW = Math.max(180, Math.min(640, Math.round(boxEl.offsetWidth / 2) * 2));
        const nextH = Math.max(64, Math.min(600, Math.round(boxEl.offsetHeight / 2) * 2));
        values[wKey] = nextW;
        values[hKey] = nextH;
        this.saveWidgetSettings(id);
        if (entry.ready) entry.bridgeHandle.send({type: 'settings', version: 1, values: {[wKey]: nextW, [hKey]: nextH}});
        if (this.selectedWidgetId === id) this.renderWidgetSettingsPanel();
      };
      resizeHandle.addEventListener('pointerup', finishResize);
      resizeHandle.addEventListener('pointercancel', finishResize);
    }

    async openWidgetSettings(id) {
      const pkg = this.widgetCatalog.find(w => w.id === id);
      if (!pkg) return;
      const manifest = await this.ensureWidgetManifest(pkg);
      this.loadSavedWidgetSettings(manifest);
      this.selectedWidgetId = id;
      this.renderWidgetList();
      this.renderWidgetSettingsPanel();
    }

    renderWidgetList() {
      const list = document.querySelector('#widget-list');
      const countEl = document.querySelector('#widget-active-count');
      if (!list) return;
      list.innerHTML = '';
      if (countEl) countEl.textContent = `${this.activeWidgets.size} 已启用`;

      for (const pkg of this.widgetCatalog) {
        const enabled = this.activeWidgets.has(pkg.id);
        const selected = this.selectedWidgetId === pkg.id;
        const tile = document.createElement('div');
        tile.className = 'wallpaper-tile' + (enabled || selected ? ' is-selected' : '');
        const thumbUrl = `${this.widgetsBase}${pkg.slug}/${pkg.thumbnail || 'thumbnail.png'}`;
        tile.innerHTML = `
          <img src="${thumbUrl}" alt="${pkg.name}" loading="lazy">
          <div class="wallpaper-tile-foot">
            <strong>${pkg.name}</strong>
            <div class="widget-tile-actions">
              <button type="button" class="widget-toggle-pill ${enabled ? 'is-on' : ''}">${enabled ? '已启用' : '启用'}</button>
            </div>
          </div>`;
        tile.addEventListener('click', ev => {
          if (ev.target.closest('.widget-toggle-pill')) {
            this.setWidgetEnabled(pkg.id, !enabled, true);
            if (!enabled) this.openWidgetSettings(pkg.id);
          } else {
            this.openWidgetSettings(pkg.id);
          }
        });
        list.appendChild(tile);
      }
    }

    renderWidgetSettingsPanel() {
      const section = document.querySelector('#widget-settings-section');
      const titleEl = document.querySelector('#widget-settings-title');
      const rootEl = document.querySelector('#widget-settings-root');
      if (!section || !rootEl) return;
      const id = this.selectedWidgetId;
      const pkg = this.widgetCatalog.find(w => w.id === id);
      const manifest = id ? this.widgetManifests.get(id) : null;
      const values = id ? this.widgetSettings.get(id) : null;
      if (!pkg || !manifest || !values) {
        section.hidden = true;
        return;
      }
      section.hidden = false;
      titleEl.textContent = `${pkg.name} · 参数`;
      this.renderSettingsTreeInto(manifest, values, rootEl, (k, v, rerender) => {
        this.updateWidgetSetting(id, k, v, rerender);
      });
    }

    updateWidgetSetting(id, key, value, rerenderTree) {
      const values = this.widgetSettings.get(id);
      const manifest = this.widgetManifests.get(id);
      if (!values || !manifest) return;
      values[key] = value;
      this.saveWidgetSettings(id);
      const entry = this.activeWidgets.get(id);
      if (entry) {
        this.applyWidgetBoxGeometry(id);
        if (entry.ready) entry.bridgeHandle.send({type: 'settings', version: 1, values: {[key]: value}});
      }
      if (rerenderTree) this.renderWidgetSettingsPanel();
    }

    resetSelectedWidgetSettings() {
      const id = this.selectedWidgetId;
      const manifest = id ? this.widgetManifests.get(id) : null;
      if (!id || !manifest) return;
      const defaults = {};
      for (const item of manifest.settings || []) defaults[item.key] = item.default;
      this.widgetSettings.set(id, defaults);
      this.saveWidgetSettings(id);
      const entry = this.activeWidgets.get(id);
      if (entry) {
        this.applyWidgetBoxGeometry(id);
        if (entry.ready) entry.bridgeHandle.send({type: 'settings', version: 1, values: defaults});
      }
      this.renderWidgetSettingsPanel();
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
      const isPlaying = this.audio.isPlaying();
      document.querySelector('#player-card').hidden = !isFile;
      const restoreBtn = document.querySelector('#restore-wallpaper-track-btn');
      if (restoreBtn) restoreBtn.hidden = !this.isUsingCustomTrack;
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
        this.defaultTrackLoadSeq++;
        this.isUsingCustomTrack = true;
        this.activeDefaultTrackUrl = '';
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

    async mountExportWidget(slug, width, height) {
      const iframe = document.createElement('iframe');
      iframe.setAttribute('aria-hidden', 'true');
      iframe.setAttribute('allowtransparency', 'true');
      iframe.style.cssText = `position:fixed;left:-99999px;top:0;width:${width}px;height:${height}px;border:0;opacity:0.01;pointer-events:none;background:transparent;`;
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

      const html = await this.buildInjectedHtml(slug, bridgeHandle.id, true, this.widgetsBase);
      iframe.srcdoc = html;
      await Promise.race([readyPromise, new Promise((_, rej) => setTimeout(() => rej(new Error('导出挂件初始化超时')), 15000))]);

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

      const wasPlaying = this.audio.isPlaying();
      if (wasPlaying) this.audio.pausePlayback();

      try {
        const vw = Math.max(320, window.innerWidth);
        const vh = Math.max(240, window.innerHeight);
        const exportWidgets = [];
        for (const [id, entry] of this.activeWidgets.entries()) {
          const rect = entry.boxEl.getBoundingClientRect();
          exportWidgets.push({
            id,
            slug: entry.pkg.slug,
            settings: {...(this.widgetSettings.get(id) || {})},
            relX: rect.left / vw,
            relY: rect.top / vh,
            relW: rect.width / vw,
            relH: rect.height / vh
          });
        }
        const result = await window.museWebExporter.exportOfflineMp4({
          mountExportIframe: (w, h) => this.mountExportIframe(w, h),
          mountExportWidget: (slug, w, h) => this.mountExportWidget(slug, w, h),
          exportWidgets,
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

      // Auto-collapsing mini player dock (hover only for mouse; tap orb toggles cleanly on touch)
      this.dockEl.addEventListener('pointerenter', ev => {
        if (ev.pointerType !== 'mouse') return;
        this.dockHovered = true;
        clearTimeout(this.dockCollapseTimer);
        this.dockEl.classList.remove('is-collapsed');
      });
      this.dockEl.addEventListener('pointerleave', ev => {
        if (ev.pointerType !== 'mouse') return;
        this.dockHovered = false;
        this.scheduleDockCollapse(2400);
      });
      document.querySelector('#dock-orb').addEventListener('click', ev => {
        ev.stopPropagation();
        clearTimeout(this.dockCollapseTimer);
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
        this.kickWallpaperVideos();
        if (!this.waitingForAudioGesture) return;
        const ok = await this.audio.unlockDefaultTrack();
        if (ok) {
          this.waitingForAudioGesture = false;
          this.unlockedAtMs = performance.now();
          this.setAutoplayPillVisible(false);
          this.pushMediaToPreview();
          this.updateAudioUi();
          this.scheduleDockCollapse(3200);
        }
      });

      document.querySelector('#dock-play').addEventListener('click', async () => {
        if (performance.now() - this.unlockedAtMs < 450) {
          return;
        }
        if (this.waitingForAudioGesture) {
          const ok = await this.audio.unlockDefaultTrack();
          if (ok) {
            this.waitingForAudioGesture = false;
            this.unlockedAtMs = performance.now();
            this.setAutoplayPillVisible(false);
            this.pushMediaToPreview();
            this.updateAudioUi();
            this.scheduleDockCollapse(3200);
          }
          setTimeout(() => this.kickWallpaperVideos(), 140);
          return;
        }
        if (this.audio.mode === 'file') {
          this.audio.togglePlay();
          this.updateAudioUi();
          setTimeout(() => this.kickWallpaperVideos(), 140);
        } else if (this.audio.fileBuffer || this.audio.fileUrl || this.audio.decodedBuffer) {
          this.activateMode('file');
          setTimeout(() => this.kickWallpaperVideos(), 140);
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
      const endDockSeek = () => {
        if (this.dockSeeking) {
          this.dockSeeking = false;
          this.scheduleDockCollapse(2600);
        }
      };
      dockSeek.addEventListener('pointerdown', () => { this.dockSeeking = true; });
      window.addEventListener('pointerup', endDockSeek);
      window.addEventListener('pointercancel', endDockSeek);
      dockSeek.addEventListener('change', endDockSeek);
      dockSeek.addEventListener('input', ev => {
        const t = Number(ev.target.value);
        const dur = this.audio.getDuration();
        const pct = dur > 0 ? Math.max(0, Math.min(100, (t / dur) * 100)) : 0;
        dockSeek.style.setProperty('--seek-pct', `${pct.toFixed(2)}%`);
        this.audio.seek(t);
        document.querySelector('#dock-time').textContent = `${formatTime(t)} / ${formatTime(dur)}`;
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
        setTimeout(() => this.kickWallpaperVideos(), 140);
      });
      document.querySelector('#restore-wallpaper-track-btn')?.addEventListener('click', () => {
        const track = this.activePackage?.defaultTrack || this.defaultTrackInfo;
        if (!track?.url) return;
        this.isUsingCustomTrack = false;
        this.loadDefaultTrack(track, {autoPlay: true});
      });
      document.querySelector('#seek-bar').addEventListener('input', ev => {
        this.audio.seek(Number(ev.target.value));
        this.pushMediaPositionToPreview(performance.now() / 1000, true);
      });
      document.querySelector('#volume-bar').addEventListener('input', ev => {
        this.audio.setVolume(Number(ev.target.value));
      });
      this.audio.onPlaybackStateChange(evName => {
        if (evName === 'duration') {
          const dur = this.audio.getDuration();
          if (dur > 0) {
            this.loadedDuration = dur;
            const defaultEnd = Math.min(dur, 15);
            document.querySelector('#export-end').value = defaultEnd.toFixed(1);
            this.updateAudioUi();
            this.pushMediaPositionToPreview(performance.now() / 1000, true);
          }
          return;
        }
        if (evName === 'play') {
          const dur = this.audio.getDuration();
          if (dur > 0) this.loadedDuration = dur;
          this.updateAudioUi();
          this.pushMediaPositionToPreview(performance.now() / 1000, true);
          setTimeout(() => this.kickWallpaperVideos(), 160);
          return;
        }
        if (evName === 'pause') {
          // Recover automatically if mobile OS paused HTMLAudioElement due to media-focus theft during wallpaper switch
          if (!this.audio.useBufferPlayback && !this.audio.userPaused && this.audio.mode === 'file' && !document.hidden && performance.now() < this.wallpaperSwitchUntil) {
            setTimeout(() => this.audio.ensurePlayingIfExpected(), 140);
            return;
          }
          this.updateAudioUi();
          this.pushMediaPositionToPreview(performance.now() / 1000, true);
          return;
        }
        if (evName === 'seeked') {
          this.pushMediaPositionToPreview(performance.now() / 1000, true);
        }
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
      document.querySelector('#widget-settings-reset')?.addEventListener('click', () => this.resetSelectedWidgetSettings());
      document.addEventListener('visibilitychange', () => {
        if (!document.hidden) {
          this.audio.armContextFromGesture();
          this.audio.ensurePlayingIfExpected();
          this.kickWallpaperVideos();
        }
      });

      window.addEventListener('resize', () => {
        for (const id of this.activeWidgets.keys()) this.applyWidgetBoxGeometry(id);
      });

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
