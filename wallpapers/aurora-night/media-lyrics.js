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
    '[00:00.50]夜风轻轻掠过银白的发梢',
    '[00:05.80]极光在遥远的天际缓缓铺开',
    '[00:11.40]Beneath the drifting northern veil',
    '[00:16.80]每一缕微光都落进沉静的夜空',
    '[00:22.40]听见星河与潮汐同频呼吸',
    '[00:28.00]把喧嚣留在云层之外'
  ].join('\n');

  function createController(options, callbacks = {}) {
    const mediaZone = document.querySelector('#media-zone');
    const plaque = document.querySelector('#plaque');
    const titleEl = document.querySelector('#track-title');
    const artistEl = document.querySelector('#track-artist');
    const lyricsZone = document.querySelector('#lyrics-zone');
    const currentEl = document.querySelector('#lyric-current');
    const onLineLeave = typeof callbacks.onLineLeave === 'function' ? callbacks.onLineLeave : null;

    let settings = {...options};
    let meta = {title: '', artist: '', album: ''};
    let rawLyrics = '';
    let cues = [];
    let timeline = null;
    let audioActive = false;
    let timer = 0;
    let lastCurrentText = '';
    let previewLoop = false;
    let suppressNextDissolve = false;
    let state = {
      visible: false,
      playing: false,
      hasPlaque: false,
      hasLyrics: false,
      currentLine: ''
    };

    function clearTimer() {
      if (timer) {
        clearTimeout(timer);
        timer = 0;
      }
    }

    function fitTextVar(element, container, varName, minScale) {
      const rootStyle = document.documentElement.style;
      rootStyle.setProperty(varName, '1');
      if (!element.textContent) return;
      const available = container.clientWidth * 0.94;
      const needed = element.scrollWidth;
      if (available > 40 && needed > available) {
        const ratio = Math.max(minScale, Math.min(1, available / needed));
        rootStyle.setProperty(varName, ratio.toFixed(4));
      }
    }

    function fitSingleLine() {
      fitTextVar(titleEl, plaque, '--title-fit', 0.6);
      fitTextVar(currentEl, lyricsZone, '--line-fit', 0.65);
    }

    function currentPosition(now) {
      if (!timeline || !Number.isFinite(timeline.position)) return null;
      const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
      let pos = timeline.position + ((now - timeline.received) / 1000) * rate;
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

    function triggerDissolveIfNeeded(departingText) {
      if (!departingText || !onLineLeave || !settings.lyricDissolve || suppressNextDissolve) return false;
      if (mediaZone.classList.contains('is-hidden') || currentEl.classList.contains('is-blank')) return false;
      return Boolean(onLineLeave(departingText, currentEl));
    }

    function render() {
      clearTimer();
      const now = performance.now();
      const hasMeta = Boolean(meta.title || meta.artist);
      const mediaPlaying = Boolean(timeline && timeline.playing);
      // Hide media overlay when playback is paused and no audio is active.
      const sessionActive = hasMeta && (mediaPlaying || (!timeline && audioActive));

      const showPlaque = Boolean(settings.showNowPlaying && sessionActive);
      if (showPlaque) {
        const primary = meta.title || meta.artist;
        const secondary = meta.title ? meta.artist : '';
        if (titleEl.textContent !== primary) {
          titleEl.textContent = primary;
          fitTextVar(titleEl, plaque, '--title-fit', 0.6);
        }
        artistEl.textContent = secondary;
        artistEl.classList.toggle('is-hidden', !secondary);
        plaque.classList.remove('is-empty');
      } else {
        plaque.classList.add('is-empty');
      }

      let currentText = '';
      let hasLyricDisplay = false;

      if (settings.showLyrics && sessionActive && cues.length && timeline) {
        const pos = currentPosition(now);
        if (pos !== null) {
          const index = findCueIndex(pos);
          currentText = index >= 0 ? cues[index].text : '';
          hasLyricDisplay = Boolean(currentText);

          const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
          if (rate > 0) {
            const upcoming = cues[index + 1];
            let delayMs = 0;
            if (upcoming) {
              delayMs = ((upcoming.time - pos) * 1000) / rate;
            } else if (previewLoop && timeline.duration > 0) {
              const untilWrap = Math.max(0.05, timeline.duration - (pos - (settings.lyricsOffsetMs || 0) / 1000));
              delayMs = (untilWrap * 1000) / rate;
            }
            if (delayMs > 0) {
              timer = setTimeout(render, Math.max(16, Math.min(2147483647, Math.ceil(delayMs))));
            }
          }
        }
      }

      let dissolved = false;
      if (lastCurrentText && currentText !== lastCurrentText) {
        dissolved = triggerDissolveIfNeeded(lastCurrentText);
      }
      suppressNextDissolve = false;

      if (hasLyricDisplay) {
        if (currentText !== lastCurrentText || currentEl.textContent !== currentText) {
          currentEl.textContent = currentText;
          fitTextVar(currentEl, lyricsZone, '--line-fit', 0.65);
          currentEl.classList.remove('is-blank', 'is-entering', 'is-entering-staggered');
          void currentEl.offsetWidth;
          currentEl.classList.add(dissolved ? 'is-entering-staggered' : 'is-entering');
        }
        lastCurrentText = currentText;
      } else {
        currentEl.textContent = '';
        currentEl.classList.add('is-blank');
        currentEl.classList.remove('is-entering', 'is-entering-staggered');
        lastCurrentText = '';
      }

      const zoneVisible = showPlaque || hasLyricDisplay;
      mediaZone.classList.toggle('is-hidden', !zoneVisible);

      state = {
        visible: zoneVisible,
        playing: mediaPlaying,
        hasPlaque: showPlaque,
        hasLyrics: hasLyricDisplay,
        currentLine: currentText
      };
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
        render();
      } else if (data.type === 'mediaPosition') {
        if (timeline && Number.isFinite(data.position)) {
          const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
          const predicted = timeline.position + ((performance.now() - timeline.received) / 1000) * rate;
          if (Math.abs(predicted - data.position) > 1.8) {
            suppressNextDissolve = true;
          }
        }
        timeline = Number.isFinite(data.position)
          ? {
              position: data.position,
              duration: data.duration > 0 ? data.duration : Infinity,
              playing: Boolean(data.playing),
              rate: Number.isFinite(data.rate) ? data.rate : 1,
              received: performance.now()
            }
          : null;
        render();
      }
    }

    function setSettings(next) {
      settings = {...next};
      render();
      fitSingleLine();
    }

    function setAudioActive(active) {
      const flag = Boolean(active);
      if (flag === audioActive) return;
      audioActive = flag;
      render();
    }

    function startPreview(mode) {
      if (mode.empty) return;
      previewLoop = !mode.paused;
      receive({
        type: 'media',
        version: 1,
        title: '极光夜咏 · Aurora Nocturne',
        artist: 'muse · 本地预览',
        album: 'Northern Sky',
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

    document.addEventListener('visibilitychange', () => {
      if (document.hidden) clearTimer();
      else {
        suppressNextDissolve = true;
        render();
      }
    });

    return Object.freeze({receive, setSettings, setAudioActive, startPreview, getState, render, fitSingleLine});
  }

  window.museAuroraMedia = Object.freeze({createController, parseLrc, isCreditLine});
})();
