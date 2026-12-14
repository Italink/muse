(() => {
  'use strict';

  const clean = (value, max = 320) =>
    typeof value === 'string'
      ? value.replace(/[\u0000-\u001f]+/g, ' ').replace(/\s+/g, ' ').trim().slice(0, max)
      : '';

  const WEEKDAYS = ['星期日', '星期一', '星期二', '星期三', '星期四', '星期五', '星期六'];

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
    '[00:00.50]夏风拂过逆光里翻飞的发梢',
    '[00:05.80]晴空尽头积云正奔涌向远方',
    '[00:11.40]Chasing the sunlit clouds across the blue',
    '[00:16.80]把温柔与盛夏一并交给这一阵晴风',
    '[00:22.40]阳光落在张开的白色衣袖之间',
    '[00:28.00]闭上眼听见云海与心跳共振'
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

  function createController(initialSettings) {
    const idleClockEl = document.querySelector('#idle-clock');
    const clockHhEl = document.querySelector('#clock-hh');
    const clockColonEl = document.querySelector('#clock-colon');
    const clockMmEl = document.querySelector('#clock-mm');
    const clockDateEl = document.querySelector('#clock-date');
    const miniClockEl = document.querySelector('#mini-clock');

    const mediaZone = document.querySelector('#media-zone');
    const plaque = document.querySelector('#plaque');
    const titleEl = document.querySelector('#track-title');
    const sepEl = document.querySelector('#track-sep');
    const artistEl = document.querySelector('#track-artist');
    const lyricsZone = document.querySelector('#lyrics-zone');
    const outgoingEl = document.querySelector('#lyric-outgoing');
    const currentEl = document.querySelector('#lyric-current');
    const rootStyle = document.documentElement.style;

    let settings = {...initialSettings};
    let meta = {title: '', artist: '', album: ''};
    let rawLyrics = '';
    let cues = [];
    let timeline = null;
    let previewLoop = false;
    let audioActive = false;
    let currentText = '';
    let suppressNextOptics = false;
    let lastTimestamp = 0;
    let hasClock = false;
    let lastZoneOpacityStr = '';
    let lastPlaqueOpacityStr = '';
    let lastIdleOpacityStr = '';
    let lastMiniOpacityStr = '';
    let lastClockKey = '';

    const zoneFade = createFade(0.55, 0.22, 1, 0.36, 1);
    const plaqueFade = createFade(0.45, 0.22, 1, 0.36, 1);
    const idleClockFade = createFade(0.58, 0.22, 1, 0.36, 1);
    const miniClockFade = createFade(0.48, 0.22, 1, 0.36, 1);

    const lyricEnter = {
      active: false,
      elapsed: 0,
      delay: 0,
      duration: 0.50,
      optical: true,
      progress: 1,
      opacity: 0,
      blur: 0,
      tx: 0,
      ty: 0
    };

    const lyricLeave = {
      active: false,
      text: '',
      elapsed: 0,
      duration: 0.56,
      optical: true,
      progress: 1,
      opacity: 0,
      blur: 0,
      tx: 0,
      ty: 0
    };

    let state = {
      visible: false,
      playing: false,
      hasPlaque: false,
      hasLyrics: false,
      currentLine: '',
      outgoingLine: '',
      zoneOpacity: 0,
      plaqueOpacity: 0,
      enterOpacity: 0,
      leaveOpacity: 0,
      clockVisible: false,
      clockOpacity: 0,
      miniClockOpacity: 0
    };

    function clearVisualStyles(el) {
      el.style.opacity = '';
      el.style.transform = '';
      el.style.filter = '';
      el.style.letterSpacing = '';
    }

    function fitTitle() {
      const avail = plaque.clientWidth * 0.58;
      if (!avail || !titleEl.textContent) {
        rootStyle.setProperty('--title-fit', '1');
        return;
      }
      rootStyle.setProperty('--title-fit', '1');
      const needed = titleEl.scrollWidth;
      const ratio = needed > avail ? clamp((avail / needed) * 0.98, 0.72, 1) : 1;
      rootStyle.setProperty('--title-fit', ratio.toFixed(3));
    }

    function fitSingleLine() {
      const avail = lyricsZone.clientWidth * 0.96;
      if (!avail || !currentEl.textContent) {
        rootStyle.setProperty('--line-fit', '1');
        return;
      }
      rootStyle.setProperty('--line-fit', '1');
      const needed = currentEl.scrollWidth;
      const ratio = needed > avail ? clamp((avail / needed) * 0.98, 0.62, 1) : 1;
      rootStyle.setProperty('--line-fit', ratio.toFixed(3));
    }

    function updateWallClock(timestamp, offline) {
      let hh, mm, dateLabel;
      if (offline) {
        hh = '12';
        mm = '00';
        dateLabel = 'SUMMER BREEZE';
      } else {
        const now = new Date();
        hh = String(now.getHours()).padStart(2, '0');
        mm = String(now.getMinutes()).padStart(2, '0');
        dateLabel = `${now.getMonth() + 1}月${now.getDate()}日 · ${WEEKDAYS[now.getDay()]}`;
      }
      const key = `${hh}:${mm}|${dateLabel}`;
      if (key !== lastClockKey) {
        lastClockKey = key;
        clockHhEl.textContent = hh;
        clockMmEl.textContent = mm;
        clockDateEl.textContent = dateLabel;
        miniClockEl.textContent = `${hh}:${mm}`;
      }
      const colonAlpha = offline ? 0.82 : 0.54 + 0.42 * (0.5 + 0.5 * Math.cos(timestamp * Math.PI));
      clockColonEl.style.opacity = colonAlpha.toFixed(3);
    }

    function applyEnterVisuals() {
      if (!currentText) {
        currentEl.style.opacity = '0';
        currentEl.style.transform = '';
        currentEl.style.filter = '';
        return;
      }
      if (!lyricEnter.active) {
        currentEl.style.opacity = '1';
        currentEl.style.transform = 'translate3d(0,0,0)';
        currentEl.style.filter = 'none';
        return;
      }
      if (lyricEnter.elapsed < lyricEnter.delay) {
        currentEl.style.opacity = '0';
        currentEl.style.transform = `translate3d(${(lyricEnter.optical ? 14 : 4).toFixed(2)}px,1.5px,0)`;
        currentEl.style.filter = lyricEnter.optical ? 'blur(4.2px) brightness(1.22)' : 'none';
        return;
      }
      const p = clamp((lyricEnter.elapsed - lyricEnter.delay) / lyricEnter.duration, 0, 1);
      const eased = cubicBezierY(p, 0.16, 1, 0.3, 1);
      const opacity = eased;
      const tx = (lyricEnter.optical ? 14 : 4) * (1 - eased);
      const ty = (lyricEnter.optical ? 1.5 : 0) * (1 - eased);
      const blur = lyricEnter.optical ? 4.2 * (1 - eased) : 0;
      const bright = lyricEnter.optical ? 1 + 0.22 * (1 - eased) : 1;

      lyricEnter.progress = p;
      lyricEnter.opacity = opacity;
      lyricEnter.blur = blur;
      lyricEnter.tx = tx;
      lyricEnter.ty = ty;

      currentEl.style.opacity = opacity.toFixed(4);
      currentEl.style.transform = `translate3d(${tx.toFixed(2)}px,${ty.toFixed(2)}px,0)`;
      currentEl.style.filter = blur > 0.06
        ? `blur(${blur.toFixed(2)}px) brightness(${bright.toFixed(3)})`
        : 'none';
    }

    function applyLeaveVisuals() {
      if (!lyricLeave.active || !lyricLeave.text) {
        outgoingEl.classList.add('is-blank');
        outgoingEl.style.opacity = '0';
        outgoingEl.style.transform = 'translate3d(0,-50%,0)';
        outgoingEl.style.filter = 'none';
        outgoingEl.style.letterSpacing = '';
        return;
      }
      outgoingEl.classList.remove('is-blank');
      const p = clamp(lyricLeave.elapsed / lyricLeave.duration, 0, 1);
      const eased = cubicBezierY(p, 0.22, 0.85, 0.32, 1);
      const opacity = Math.pow(1 - p, 1.35);
      const tx = -(lyricLeave.optical ? 22 : 5) * eased;
      const ty = -(lyricLeave.optical ? 4.5 : 0) * eased;
      const blur = lyricLeave.optical ? 7.8 * eased : 0;
      const bright = lyricLeave.optical ? 1 + 0.44 * eased : 1;
      const spacing = lyricLeave.optical ? 0.08 + 0.045 * eased : 0.08;

      lyricLeave.progress = p;
      lyricLeave.opacity = opacity;
      lyricLeave.blur = blur;
      lyricLeave.tx = tx;
      lyricLeave.ty = ty;

      outgoingEl.style.opacity = opacity.toFixed(4);
      outgoingEl.style.transform = `translate3d(${tx.toFixed(2)}px,calc(-50% + ${ty.toFixed(2)}px),0)`;
      outgoingEl.style.filter = blur > 0.06
        ? `blur(${blur.toFixed(2)}px) brightness(${bright.toFixed(3)})`
        : 'none';
      outgoingEl.style.letterSpacing = `${spacing.toFixed(4)}em`;
    }

    function startLeave(oldText) {
      if (!oldText) return;
      lyricLeave.active = true;
      lyricLeave.text = oldText;
      lyricLeave.elapsed = 0;
      lyricLeave.optical = Boolean(settings.lyricOptics);
      lyricLeave.duration = lyricLeave.optical ? 0.56 : 0.34;
      lyricLeave.progress = 0;
      outgoingEl.textContent = oldText;
      applyLeaveVisuals();
    }

    function startEnter(staggered) {
      lyricEnter.active = true;
      lyricEnter.elapsed = 0;
      lyricEnter.optical = Boolean(settings.lyricOptics);
      lyricEnter.delay = staggered && lyricEnter.optical ? 0.14 : 0;
      lyricEnter.duration = lyricEnter.optical ? 0.50 : 0.32;
      lyricEnter.progress = 0;
      applyEnterVisuals();
    }

    function findCueIndex(pos) {
      let lo = 0;
      let hi = cues.length - 1;
      let ans = -1;
      while (lo <= hi) {
        const mid = (lo + hi) >> 1;
        if (cues[mid].time <= pos) {
          ans = mid;
          lo = mid + 1;
        } else {
          hi = mid - 1;
        }
      }
      return ans;
    }

    function currentPosition(timestamp) {
      if (!timeline) return null;
      if (timeline.pendingStamp) {
        timeline.received = timestamp;
        timeline.pendingStamp = false;
      }
      const elapsed = timeline.playing ? Math.max(0, timestamp - timeline.received) * timeline.rate : 0;
      let pos = timeline.position + elapsed;
      if (previewLoop && timeline.duration > 0) {
        pos = pos % timeline.duration;
      } else if (timeline.duration > 0) {
        pos = Math.min(pos, timeline.duration);
      }
      return pos;
    }

    function renderPlaque() {
      const title = meta.title;
      const artist = meta.artist;
      const hasMeta = Boolean(title || artist);
      if (titleEl.textContent !== (title || artist)) {
        titleEl.textContent = title || artist;
        fitTitle();
      }
      const showArtist = Boolean(title && artist);
      if (artistEl.textContent !== (showArtist ? artist : '')) {
        artistEl.textContent = showArtist ? artist : '';
      }
      artistEl.classList.toggle('is-hidden', !showArtist);
      sepEl.classList.toggle('is-hidden', !showArtist);
      return hasMeta;
    }

    function step(timestamp, deltaSec, offline = false) {
      lastTimestamp = timestamp;
      hasClock = true;
      const dt = Math.max(0, Number(deltaSec) || 0);

      const mediaPlaying = Boolean(timeline && timeline.playing);
      const sessionActive = mediaPlaying || audioActive;
      const hasMeta = renderPlaque();
      const showPlaque = Boolean(settings.showNowPlaying && sessionActive && hasMeta);

      if (plaque.classList.contains('is-empty') === showPlaque) {
        plaque.classList.toggle('is-empty', !showPlaque);
      }

      let targetText = '';
      if (settings.showLyrics && sessionActive && cues.length) {
        const pos = currentPosition(timestamp);
        if (pos !== null) {
          const idx = findCueIndex(pos + (Number(settings.lyricsOffsetMs) || 0) / 1000);
          if (idx >= 0) targetText = cues[idx].text;
        }
      }

      if (targetText !== currentText) {
        const prevText = currentText;
        const canAnimateLeave = Boolean(prevText && !suppressNextOptics && zoneFade.current > 0.25);
        suppressNextOptics = false;
        if (canAnimateLeave) {
          startLeave(prevText);
        } else {
          lyricLeave.active = false;
          lyricLeave.text = '';
          applyLeaveVisuals();
        }
        currentText = targetText;
        currentEl.textContent = currentText;
        currentEl.classList.toggle('is-blank', !currentText);
        if (currentText) {
          fitSingleLine();
          startEnter(canAnimateLeave);
        } else {
          lyricEnter.active = false;
          lyricEnter.opacity = 0;
          clearVisualStyles(currentEl);
        }
      }

      if (lyricLeave.active) {
        lyricLeave.elapsed += dt;
        if (lyricLeave.elapsed >= lyricLeave.duration) {
          lyricLeave.active = false;
          lyricLeave.text = '';
        }
        applyLeaveVisuals();
      }

      if (lyricEnter.active && currentText) {
        lyricEnter.elapsed += dt;
        if (lyricEnter.elapsed >= lyricEnter.delay + lyricEnter.duration) {
          lyricEnter.active = false;
        }
        applyEnterVisuals();
      }

      const hasLyricDisplay = Boolean(currentText || lyricLeave.active);
      const zoneVisible = showPlaque || hasLyricDisplay;
      if (mediaZone.classList.contains('is-hidden') === zoneVisible) {
        mediaZone.classList.toggle('is-hidden', !zoneVisible);
      }

      const clockEnabled = settings.clockMode !== 'off';
      const showHeroClock = clockEnabled && !zoneVisible;
      const showMiniClock = settings.clockMode === 'always' && zoneVisible;

      if (clockEnabled) {
        updateWallClock(timestamp, offline);
      }
      if (idleClockEl.classList.contains('is-hidden') === showHeroClock) {
        idleClockEl.classList.toggle('is-hidden', !showHeroClock);
      }
      if (miniClockEl.classList.contains('is-hidden') === showMiniClock) {
        miniClockEl.classList.toggle('is-hidden', !showMiniClock);
      }

      setFadeTarget(zoneFade, zoneVisible);
      setFadeTarget(plaqueFade, showPlaque);
      setFadeTarget(idleClockFade, showHeroClock);
      setFadeTarget(miniClockFade, showMiniClock);

      const zoneAnimating = advanceFade(zoneFade, dt);
      const plaqueAnimating = advanceFade(plaqueFade, dt);
      const idleAnimating = advanceFade(idleClockFade, dt);
      const miniAnimating = advanceFade(miniClockFade, dt);

      const zoneOpacityStr = zoneFade.current.toFixed(4);
      const plaqueOpacityStr = plaqueFade.current.toFixed(4);
      const idleOpacityStr = idleClockFade.current.toFixed(4);
      const miniOpacityStr = miniClockFade.current.toFixed(4);

      if (lastZoneOpacityStr !== zoneOpacityStr) {
        lastZoneOpacityStr = zoneOpacityStr;
        mediaZone.style.opacity = zoneOpacityStr;
      }
      if (lastPlaqueOpacityStr !== plaqueOpacityStr) {
        lastPlaqueOpacityStr = plaqueOpacityStr;
        plaque.style.opacity = plaqueOpacityStr;
      }
      if (lastIdleOpacityStr !== idleOpacityStr) {
        lastIdleOpacityStr = idleOpacityStr;
        idleClockEl.style.opacity = idleOpacityStr;
      }
      if (lastMiniOpacityStr !== miniOpacityStr) {
        lastMiniOpacityStr = miniOpacityStr;
        miniClockEl.style.opacity = miniOpacityStr;
      }

      state = {
        visible: zoneVisible,
        playing: mediaPlaying,
        hasPlaque: showPlaque,
        hasLyrics: hasLyricDisplay,
        currentLine: currentText,
        outgoingLine: lyricLeave.active ? lyricLeave.text : '',
        zoneOpacity: Number(zoneFade.current.toFixed(4)),
        plaqueOpacity: Number(plaqueFade.current.toFixed(4)),
        enterOpacity: Number(lyricEnter.opacity.toFixed(4)),
        leaveOpacity: Number((lyricLeave.active ? lyricLeave.opacity : 0).toFixed(4)),
        clockVisible: showHeroClock,
        clockOpacity: Number(idleClockFade.current.toFixed(4)),
        miniClockOpacity: Number(miniClockFade.current.toFixed(4))
      };

      return zoneAnimating || plaqueAnimating || idleAnimating || miniAnimating ||
        lyricEnter.active || lyricLeave.active || clockEnabled ||
        (settings.showLyrics && sessionActive && cues.length > 0 && mediaPlaying);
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
        meta = nextMeta;
        if (changed) {
          timeline = null;
        }
        const lyricsBody = typeof data.lyrics === 'string' ? data.lyrics.slice(0, 160000) : '';
        if (lyricsBody !== rawLyrics) {
          rawLyrics = lyricsBody;
          cues = parseLrc(lyricsBody);
        }
      } else if (data.type === 'mediaPosition') {
        if (timeline && hasClock && timeline.received !== null && Number.isFinite(data.position)) {
          const rate = timeline.playing && Number.isFinite(data.rate) ? timeline.rate : 0;
          const predicted = timeline.position + Math.max(0, lastTimestamp - timeline.received) * rate;
          if (Math.abs(predicted - data.position) > 1.8) {
            suppressNextOptics = true;
          }
        }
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
      fitTitle();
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
        title: '盛夏晴风 · Summer Breeze',
        artist: 'muse',
        album: 'Sunlit Sky',
        lyrics: mode.instrumental ? '' : demoLyrics
      });
      receive({
        type: 'mediaPosition',
        version: 1,
        position: mode.instrumental ? 4 : mode.dissolveDemo ? 10.6 : 6.2,
        duration: 33.5,
        playing: !mode.paused && !mode.silent,
        rate: 1
      });
    }

    function getState() {
      return {...state};
    }

    return Object.freeze({
      receive,
      setSettings,
      setAudioActive,
      step,
      fitSingleLine,
      startPreview,
      getState
    });
  }

  window.museSummerMedia = Object.freeze({createController});
})();
