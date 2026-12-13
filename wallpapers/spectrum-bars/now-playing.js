(() => {
  const port = window.muse ?? window.chrome?.webview;
  const track = document.querySelector('#media-track'), cover = document.querySelector('#media-cover');
  const text = document.querySelector('#media-text'), title = document.querySelector('#media-title');
  const artist = document.querySelector('#media-artist'), lyric = document.querySelector('#media-lyric');
  let options = {...settings}, media = {}, timeline = null, lines = [];
  let pendingCover = Promise.resolve(), resolveCover = null, lastTimestamp = 0;
  function settleCover() {
    if (!resolveCover) return;
    const done = resolveCover;
    resolveCover = null;
    done();
  }
  function parseLrc(body) {
    const offset = Number(body.match(/\[offset\s*:\s*([+-]?\d+)\]/i)?.[1] || 0) / 1000;
    const result = [];
    for (const row of body.split(/\r?\n/)) {
      const stamps = [...row.matchAll(/\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g)];
      if (!stamps.length) continue;
      const words = row.slice(stamps.at(-1).index + stamps.at(-1)[0].length).trim();
      for (const [, minute, second, fraction] of stamps) result.push({time:Number(minute) * 60 + Number(second) + Number('0.' + (fraction || '0')) + offset, words});
    }
    return result.sort((a,b) => a.time - b.time);
  }
  function paintMedia() {
    const image = options.showCover && /^data:image\/(png|jpeg);base64,/.test(media.cover || '') ? media.cover : '';
    if (image) {
      if (cover.getAttribute('src') !== image) {
        cover.hidden = true;
        settleCover();
        pendingCover = new Promise(resolve => { resolveCover = resolve; });
        cover.src = image;
      } else {
        cover.hidden = !cover.complete || !cover.naturalWidth;
      }
    } else {
      settleCover();
      pendingCover = Promise.resolve();
      cover.removeAttribute('src');
      cover.hidden = true;
    }
    title.textContent = media.title || '';
    artist.textContent = [media.artist,media.album].filter(Boolean).join(' · ');
    artist.hidden = !artist.textContent;
    text.hidden = !options.showNowPlaying || !media.title;
    track.hidden = cover.hidden && text.hidden;
    window.museAmbient.setArtwork(media.cover || '');
    measureMedia();
  }
  function paintLyrics(timestamp = lastTimestamp, advance = false, warmup = false) {
    if (advance) lastTimestamp = timestamp;
    let words = '';
    let ticking = false;
    if (options.showLyrics && lines.length && timeline && Number.isFinite(timeline.position)) {
      if (advance && timeline.pendingStamp) {
        timeline.received = timestamp;
        timeline.pendingStamp = false;
      }
      if (warmup) return false;
      const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
      const elapsed = advance && timeline.received !== null ? Math.max(0, timestamp - timeline.received) : 0;
      const position = Math.max(0, Math.min(timeline.duration || Infinity, timeline.position + elapsed * rate)) + options.lyricsOffsetMs / 1000;
      let first = 0, last = lines.length;
      while (first < last) {const mid = (first + last) >>> 1; if (lines[mid].time <= position) first = mid + 1; else last = mid;}
      words = lines[first - 1]?.words || '';
      const upcoming = lines[first];
      ticking = rate > 0 && Boolean(upcoming && upcoming.time <= (timeline.duration || Infinity) + options.lyricsOffsetMs / 1000);
    }
    if (warmup) return false;
    if (lyric.textContent !== words || lyric.hidden !== !words) {
      lyric.textContent = words;
      lyric.hidden = !words;
      measureMedia();
    }
    return ticking;
  }
  function receive(data) {
    if (data?.version !== 1) return;
    if (data.type === 'media') {media = data; lines = parseLrc(data.lyrics || ''); timeline = null; paintMedia();}
    else if (data.type === 'mediaPosition') timeline = {...data, received: null, pendingStamp: true};
    else return;
    paintLyrics(lastTimestamp, false);
    window.dispatchEvent(new Event('muse:activity'));
  }
  cover.addEventListener('load', () => { paintMedia(); settleCover(); window.dispatchEvent(new Event('muse:activity')); });
  cover.addEventListener('error', () => { cover.hidden = true; track.hidden = text.hidden; measureMedia(); settleCover(); window.dispatchEvent(new Event('muse:activity')); });
  window.addEventListener('muse:settings', event => { options = {...event.detail}; paintMedia(); paintLyrics(lastTimestamp, false); });
  window.museNowPlaying = {
    step(timestamp, warmup = false) { return paintLyrics(timestamp, true, warmup); },
    whenReady: () => pendingCover,
  };
  if (port) port.addEventListener('message', ({data}) => receive(data));
  else if (query.get('empty') !== '1') {
    const art = document.createElement('canvas'); art.width = art.height = 256;
    const painter = art.getContext('2d'), gradient = painter.createLinearGradient(0,0,256,256);
    gradient.addColorStop(0,'#285b67'); gradient.addColorStop(1,'#172b48'); painter.fillStyle = gradient; painter.fillRect(0,0,256,256);
    painter.fillStyle = '#9eb8ae'; painter.beginPath(); painter.arc(189,30,106,0,Math.PI * 2); painter.fill();
    painter.fillStyle = '#153848'; painter.beginPath(); painter.ellipse(80,265,150,100,0,0,Math.PI * 2); painter.fill();
    painter.fillStyle = '#e9e4d9'; painter.font = '19px sans-serif'; painter.fillText('AFTER',24,159); painter.fillText('HOURS',24,186);
    receive({type:'media',version:1,title:'After Hours',artist:'muse · 本地预览',album:'Nocturne Sessions',cover:art.toDataURL(),lyrics:'[00:00.00]让声音，成为此刻的风景\n[00:08.00]留一点安静，给漫长的夜晚'});
    receive({type:'mediaPosition',version:1,position:1,duration:120,playing:false,rate:1});
  }
  paintMedia(); paintLyrics();
})();
