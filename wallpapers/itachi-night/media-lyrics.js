(() => {
  'use strict';

  const clean = (value, max = 320) =>
    typeof value === 'string'
      ? value.replace(/[\u0000-\u001f]+/g, ' ').replace(/\s+/g, ' ').trim().slice(0, max)
      : '';

  const creditRoles = new Set((
    '词 曲 作词 作曲 词曲 作词作曲 填词 编曲 编写 编配 演唱 原唱 和声 和音 配唱 混音 混录 录音 母带 母带处理 监制 音乐监制 制作 制作人 音乐制作人 录音师 混音师 母带工程师 出品 出品人 发行 统筹 吉他 贝斯 键盘 鼓 弦乐 歌词 改编 策划 宣发 推广 歌手 专辑 作詞 作曲 詞 曲 詞曲 編曲 製作人 監製 錄音 混音師 ' +
    'lyrics lyricsby lyricist wordsby music musicby composer composedby arranger arrangedby producer producedby mixedby mastering songwriter vocals guitar bass drums keyboards'
  ).split(' '));

  function isCreditLine(text) {
    const match = text.match(/^[（(【[]?\s*(.{1,35}?)\s*(?:[:：﹕︰]|\s[-–—]\s)\s*(\S.*)$/u);
    if (!match) return false;
    const head = match[1].toLowerCase().replace(/[\s\u200b\ufeff]/gu, '');
    return head.split(/[/／&＆、+]+/u).every(token => creditRoles.has(token));
  }

  function parseLrc(source) {
    if (typeof source !== 'string' || !source) return [];
    const body = source.slice(0, 160000);
    const offset = Number(body.match(/\[offset\s*:\s*([+-]?\d+)\]/i)?.[1] || 0) / 1000;
    const rows = [];
    for (const line of body.split(/\r?\n/)) {
      const stamps = [...line.matchAll(/\[(\d{1,3}):([0-5]?\d)(?:[.:](\d{1,3}))?\]/g)];
      if (!stamps.length) continue;
      const last = stamps[stamps.length - 1];
      const rawText = clean(
        line.slice(last.index + last[0].length).replace(/<\d+:\d{1,2}(?:[.:]\d+)?>/g, ''),
        400
      );
      const text = isCreditLine(rawText) ? '' : rawText;
      for (const [, minute, second, fraction] of stamps) {
        const time = Number(minute) * 60 + Number(second) + Number('0.' + (fraction || '0')) + offset;
        rows.push({time, text});
      }
    }
    rows.sort((a, b) => a.time - b.time);
    const merged = [];
    for (const cue of rows) {
      if (merged.length && Math.abs(merged[merged.length - 1].time - cue.time) < 0.001) {
        if (!merged[merged.length - 1].text && cue.text) merged[merged.length - 1] = cue;
      } else {
        merged.push(cue);
      }
    }
    return merged;
  }

  const demoLyrics = [
    '[00:00.00]作词 : muse',
    '[00:00.50]夜风掠过沉默的眉宇',
    '[00:05.60]月影落在未说出口的誓言',
    '[00:11.20]Beneath the quiet crimson moon',
    '[00:16.80]孤影守望黎明前的长夜',
    '[00:22.40]唯有风声记得所有温柔'
  ].join('\n');

  const clamp = (value, low, high) => Math.max(low, Math.min(high, value));

  function cubicBezierY(t, p1x, p1y, p2x, p2y) {
    const x = clamp(t, 0, 1);
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    let u = x;
    for (let i = 0; i < 6; i++) {
      const inv = 1 - u;
      const bx = 3 * inv * inv * u * p1x + 3 * inv * u * u * p2x + u * u * u;
      const dx = 3 * inv * inv * p1x + 6 * inv * u * (p2x - p1x) + 3 * u * u * (1 - p2x);
      if (Math.abs(dx) < 1e-6) break;
      u = clamp(u - (bx - x) / dx, 0, 1);
    }
    const inv = 1 - u;
    return clamp(3 * inv * inv * u * p1y + 3 * inv * u * u * p2y + u * u * u, 0, 1);
  }

  function createFade(duration, p1x, p1y, p2x, p2y) {
    return {current: 0, from: 0, target: 0, elapsed: 0, duration, active: false, p1x, p1y, p2x, p2y};
  }

  function setFadeTarget(fade, target) {
    const clamped = target ? 1 : 0;
    if (fade.target === clamped) return;
    fade.from = fade.current;
    fade.target = clamped;
    fade.elapsed = 0;
    fade.active = Math.abs(fade.current - clamped) > 0.0005;
    if (!fade.active) fade.current = clamped;
  }

  function advanceFade(fade, dt) {
    if (!fade.active) return false;
    fade.elapsed += dt;
    const progress = fade.duration > 0 ? clamp(fade.elapsed / fade.duration, 0, 1) : 1;
    const eased = cubicBezierY(progress, fade.p1x, fade.p1y, fade.p2x, fade.p2y);
    fade.current = fade.from + (fade.target - fade.from) * eased;
    if (progress >= 1) {
      fade.current = fade.target;
      fade.active = false;
    }
    return fade.active;
  }

  function createController(options, callbacks = {}) {
    const mediaZone = document.querySelector('#media-zone');
    const plaque = document.querySelector('#plaque');
    const titleEl = document.querySelector('#track-title');
    const artistEl = document.querySelector('#track-artist');
    const lyricsZone = document.querySelector('#lyrics-zone');
    const currentEl = document.querySelector('#lyric-current');
    const onTrackChange = typeof callbacks.onTrackChange === 'function' ? callbacks.onTrackChange : null;
    const dissolve = callbacks.dissolve || null;
    const getStageScale = typeof callbacks.getStageScale === 'function' ? callbacks.getStageScale : () => 1;
    const getAwakening = typeof callbacks.getAwakening === 'function' ? callbacks.getAwakening : () => 0;

    let settings = {...options};
    let meta = {title: '', artist: '', album: ''};
    let rawLyrics = '';
    let cues = [];
    let timeline = null;
    let audioActive = false;
    let lastTimestamp = 0;
    let lastCurrentText = '';
    let lastArtistText = '';
    let lastZoneOpacityStr = '0';
    let lastPlaqueOpacityStr = '0';
    let previewLoop = false;

    const zoneFade = createFade(0.58, 0.22, 1, 0.36, 1);
    const plaqueFade = createFade(0.45, 0.25, 0.1, 0.25, 1);
    const lyricEnter = {active: false, elapsed: 0, delay: 0, duration: 0.46, opacity: 0, blur: 0, shiftX: 0};

    let state = {
      visible: false,
      playing: false,
      sessionActive: false,
      hasPlaque: false,
      hasLyrics: false,
      currentLine: '',
      zoneOpacity: 0,
      plaqueOpacity: 0
    };

    mediaZone.style.opacity = '0';
    plaque.style.opacity = '0';
    currentEl.style.opacity = '0';

    function fitTextVar(element, container, varName, minScale) {
      const rootStyle = document.documentElement.style;
      rootStyle.setProperty(varName, '1');
      if (!element.textContent) return;
      const available = container.clientWidth * 0.985;
      const needed = element.scrollWidth;
      if (available > 40 && needed > available) {
        const ratio = Math.max(minScale, Math.min(1, available / needed));
        rootStyle.setProperty(varName, ratio.toFixed(4));
      }
    }

    function fitSingleLine() {
      fitTextVar(titleEl, plaque, '--title-fit', 0.46);
      fitTextVar(currentEl, lyricsZone, '--line-fit', 0.56);
    }

    function currentPosition(timestamp) {
      if (!timeline || !Number.isFinite(timeline.position)) return null;
      const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
      const elapsed = timeline.received !== null ? Math.max(0, timestamp - timeline.received) : 0;
      let pos = timeline.position + elapsed * rate;
      if (previewLoop && timeline.duration > 0 && rate > 0) {
        pos = ((pos % timeline.duration) + timeline.duration) % timeline.duration;
      } else {
        pos = Math.max(0, Math.min(timeline.duration || Infinity, pos));
      }
      return pos + (settings.lyricsOffsetMs || 0) / 1000;
    }

    function findCueIndex(position) {
      let lo = 0;
      let hi = cues.length;
      while (lo < hi) {
        const mid = (lo + hi) >>> 1;
        if (cues[mid].time <= position) lo = mid + 1;
        else hi = mid;
      }
      return lo - 1;
    }

    function applyLyricEnterStyle() {
      const activeTime = lyricEnter.elapsed - lyricEnter.delay;
      if (activeTime <= 0) {
        lyricEnter.opacity = 0;
        lyricEnter.blur = 2.8;
        lyricEnter.shiftX = 7;
        currentEl.style.opacity = '0';
        currentEl.style.filter = 'blur(2.80px)';
        currentEl.style.transform = 'translateX(7.00px)';
        return;
      }
      const raw = clamp(activeTime / lyricEnter.duration, 0, 1);
      const eased = cubicBezierY(raw, 0.22, 1, 0.36, 1);
      const blur = (1 - eased) * 2.8;
      const shiftX = (1 - eased) * 7.0;
      lyricEnter.opacity = eased;
      lyricEnter.blur = blur;
      lyricEnter.shiftX = shiftX;
      currentEl.style.opacity = eased.toFixed(4);
      currentEl.style.filter = blur > 0.02 ? `blur(${blur.toFixed(2)}px)` : 'none';
      currentEl.style.transform = shiftX > 0.04 ? `translateX(${shiftX.toFixed(2)}px)` : 'none';
      if (raw >= 1) {
        lyricEnter.active = false;
        lyricEnter.opacity = 1;
        lyricEnter.blur = 0;
        lyricEnter.shiftX = 0;
        currentEl.style.opacity = '1';
        currentEl.style.filter = 'none';
        currentEl.style.transform = 'none';
      }
    }

    function step(timestamp = lastTimestamp, delta = 0) {
      lastTimestamp = timestamp;
      const dt = Math.max(0, Number(delta) || 0);
      if (timeline && timeline.pendingStamp) {
        timeline.received = timestamp;
        timeline.pendingStamp = false;
      }

      const hasMeta = Boolean(meta.title || meta.artist);
      const mediaPlaying = Boolean(timeline && timeline.playing);
      const sessionActive = hasMeta && (mediaPlaying || (!timeline && audioActive));

      const showPlaque = Boolean(settings.showNowPlaying && sessionActive);
      if (showPlaque) {
        const primary = meta.title || meta.artist;
        const secondary = meta.title ? meta.artist : '';
        if (titleEl.textContent !== primary) {
          titleEl.textContent = primary;
          fitTextVar(titleEl, plaque, '--title-fit', 0.46);
        }
        if (lastArtistText !== secondary || artistEl.textContent !== secondary) {
          lastArtistText = secondary;
          artistEl.textContent = secondary;
          artistEl.classList.toggle('is-hidden', !secondary);
        }
        if (plaque.classList.contains('is-empty')) plaque.classList.remove('is-empty');
      } else if (!plaque.classList.contains('is-empty')) {
        plaque.classList.add('is-empty');
      }

      let currentText = '';
      let hasLyricDisplay = false;
      if (settings.showLyrics && sessionActive && cues.length && timeline) {
        const pos = currentPosition(timestamp);
        if (pos !== null) {
          const index = findCueIndex(pos);
          currentText = index >= 0 ? cues[index].text : '';
          hasLyricDisplay = Boolean(currentText);
        }
      }

      let justEntered = false;
      if (hasLyricDisplay) {
        if (currentText !== lastCurrentText || currentEl.textContent !== currentText) {
          let spawnedDissolve = false;
          if (lastCurrentText && settings.lyricDissolve && dissolve && !currentEl.classList.contains('is-blank') && lyricEnter.opacity > 0.2) {
            spawnedDissolve = dissolve.spawn(lastCurrentText, currentEl, getStageScale(), getAwakening());
          }
          currentEl.textContent = currentText;
          fitTextVar(currentEl, lyricsZone, '--line-fit', 0.56);
          currentEl.classList.remove('is-blank');
          lyricEnter.active = true;
          lyricEnter.elapsed = 0;
          lyricEnter.delay = spawnedDissolve ? 0.28 : 0;
          justEntered = true;
        }
        lastCurrentText = currentText;
        if (lyricEnter.active) {
          if (!justEntered) lyricEnter.elapsed += dt;
          applyLyricEnterStyle();
        }
      } else {
        if (lastCurrentText && settings.lyricDissolve && dissolve && !currentEl.classList.contains('is-blank') && lyricEnter.opacity > 0.2) {
          dissolve.spawn(lastCurrentText, currentEl, getStageScale(), getAwakening());
        }
        if (lastCurrentText !== '' || currentEl.textContent !== '') currentEl.textContent = '';
        if (!currentEl.classList.contains('is-blank')) currentEl.classList.add('is-blank');
        if (lyricEnter.opacity !== 0 || currentEl.style.opacity !== '0') currentEl.style.opacity = '0';
        if (lyricEnter.blur !== 0 || currentEl.style.filter !== 'none') currentEl.style.filter = 'none';
        if (lyricEnter.shiftX !== 0 || currentEl.style.transform !== 'none') currentEl.style.transform = 'none';
        lyricEnter.active = false;
        lyricEnter.elapsed = 0;
        lyricEnter.delay = 0;
        lyricEnter.opacity = 0;
        lyricEnter.blur = 0;
        lyricEnter.shiftX = 0;
        lastCurrentText = '';
      }

      const zoneVisible = showPlaque || hasLyricDisplay;
      if (mediaZone.classList.contains('is-hidden') === zoneVisible) {
        mediaZone.classList.toggle('is-hidden', !zoneVisible);
      }

      setFadeTarget(zoneFade, zoneVisible);
      setFadeTarget(plaqueFade, showPlaque);
      const zoneAnimating = advanceFade(zoneFade, dt);
      const plaqueAnimating = advanceFade(plaqueFade, dt);
      const zoneOpacityStr = zoneFade.current.toFixed(4);
      const plaqueOpacityStr = plaqueFade.current.toFixed(4);
      if (lastZoneOpacityStr !== zoneOpacityStr) {
        lastZoneOpacityStr = zoneOpacityStr;
        mediaZone.style.opacity = zoneOpacityStr;
      }
      if (lastPlaqueOpacityStr !== plaqueOpacityStr) {
        lastPlaqueOpacityStr = plaqueOpacityStr;
        plaque.style.opacity = plaqueOpacityStr;
      }

      state = {
        visible: zoneVisible,
        playing: mediaPlaying,
        sessionActive,
        hasPlaque: showPlaque,
        hasLyrics: hasLyricDisplay,
        currentLine: currentText,
        zoneOpacity: Number(zoneFade.current.toFixed(4)),
        plaqueOpacity: Number(plaqueFade.current.toFixed(4))
      };

      return zoneAnimating || plaqueAnimating || lyricEnter.active || (settings.showLyrics && sessionActive && cues.length > 0 && mediaPlaying);
    }

    function receive(data) {
      if (data?.version !== 1) return;
      if (data.type === 'media') {
        const nextMeta = {
          title: clean(data.title, 180),
          artist: clean(data.artist, 180),
          album: clean(data.album, 180)
        };
        const changed = nextMeta.title !== meta.title || nextMeta.artist !== meta.artist || nextMeta.album !== meta.album;
        const hadPrev = Boolean(meta.title || meta.artist);
        meta = nextMeta;
        if (changed) {
          timeline = null;
          if (hadPrev && (nextMeta.title || nextMeta.artist) && onTrackChange) {
            onTrackChange(nextMeta);
          }
        }
        const lyricsBody = typeof data.lyrics === 'string' ? data.lyrics.slice(0, 160000) : '';
        if (lyricsBody !== rawLyrics) {
          rawLyrics = lyricsBody;
          cues = parseLrc(lyricsBody);
        }
      } else if (data.type === 'mediaPosition') {
        timeline = Number.isFinite(data.position)
          ? {
              position: data.position,
              duration: data.duration > 0 ? data.duration : Infinity,
              playing: Boolean(data.playing),
              rate: Number.isFinite(data.rate) ? data.rate : 1,
              received: null,
              pendingStamp: true
            }
          : null;
      }
    }

    function setSettings(next) {
      settings = {...next};
      fitSingleLine();
    }

    function setAudioActive(active) {
      audioActive = Boolean(active);
    }

    function startPreview(mode) {
      if (mode.empty) return;
      previewLoop = !mode.paused;
      receive({
        type: 'media',
        version: 1,
        title: '月夜凝视 · Crimson Nocturne',
        artist: 'muse · 本地预览',
        album: 'Itachi Uchiha',
        lyrics: mode.instrumental ? '' : demoLyrics
      });
      receive({
        type: 'mediaPosition',
        version: 1,
        position: mode.instrumental ? 3 : 5.8,
        duration: 28.0,
        playing: !mode.paused && !mode.silent,
        rate: 1
      });
    }

    function getState() {
      return {...state};
    }

    return Object.freeze({receive, setSettings, setAudioActive, startPreview, getState, step, fitSingleLine});
  }

  window.museItachiMedia = Object.freeze({createController, parseLrc, isCreditLine});
})();
