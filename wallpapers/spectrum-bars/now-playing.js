(() => {
  const port = window.muse ?? window.chrome?.webview;
  if (!port) return;
  const track = document.querySelector('#media-track');
  const cover = document.querySelector('#media-cover');
  const text = document.querySelector('#media-text');
  const title = document.querySelector('#media-title');
  const artist = document.querySelector('#media-artist');
  const lyric = document.querySelector('#media-lyric');
  let options = {showNowPlaying: true, showCover: true, showLyrics: true};
  let media = {};
  let timeline = {};
  let lines = [];

  function parseLrc(body) {
    const offset = Number(body.match(/\[offset\s*:\s*([+-]?\d+)\]/i)?.[1] ?? 0) / 1000;
    const result = [];
    for (const row of body.split(/\r?\n/)) {
      const stamps = [...row.matchAll(/\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g)];
      if (!stamps.length) continue;
      const words = row.slice(stamps.at(-1).index + stamps.at(-1)[0].length).trim();
      for (const [, minute, second, fraction] of stamps) {
        result.push({time: Number(minute) * 60 + Number(second) + Number('0.' + (fraction || '0')) + offset, words});
      }
    }
    return result.sort((a, b) => a.time - b.time);
  }

  function paintMedia() {
    const image = options.showCover && /^data:image\/(png|jpeg);base64,/.test(media.cover ?? '') ? media.cover : '';
    if (image) {
      if (cover.getAttribute('src') !== image) cover.src = image;
    } else {
      cover.removeAttribute('src');
    }
    cover.hidden = !image;
    title.textContent = media.title ?? '';
    artist.textContent = [media.artist, media.album].filter(Boolean).join(' · ');
    text.hidden = !options.showNowPlaying || !media.title;
    track.hidden = cover.hidden && text.hidden;
  }

  function paintLyrics() {
    let words = '';
    if (options.showLyrics && lines.length && Number.isFinite(timeline.position)) {
      const delta = timeline.playing ? (performance.now() - timeline.received) / 1000 * timeline.rate : 0;
      const position = Math.min(timeline.duration || Infinity, timeline.position + delta);
      let first = 0;
      let last = lines.length;
      while (first < last) {
        const middle = (first + last) >>> 1;
        if (lines[middle].time <= position) first = middle + 1;
        else last = middle;
      }
      words = lines[first - 1]?.words ?? '';
    }
    if (lyric.textContent !== words) lyric.textContent = words;
    lyric.hidden = !words;
  }

  cover.addEventListener('error', () => {
    cover.hidden = true;
    track.hidden = text.hidden;
  });
  port.addEventListener('message', ({data}) => {
    if (data?.version !== 1) return;
    if (data.type === 'settings') {
      options = {...options, ...data.values};
      paintMedia();
    } else if (data.type === 'media') {
      media = data;
      lines = parseLrc(data.lyrics ?? '');
      timeline = {};
      paintMedia();
    } else if (data.type === 'mediaPosition') {
      timeline = {...data, received: performance.now()};
    } else return;
    paintLyrics();
  });
  setInterval(paintLyrics, 80);
})();
