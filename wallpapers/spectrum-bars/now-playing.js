(() => {
  const port = window.muse ?? window.chrome?.webview;
  const track = document.querySelector('#media-track'), cover = document.querySelector('#media-cover');
  const text = document.querySelector('#media-text'), title = document.querySelector('#media-title');
  const artist = document.querySelector('#media-artist'), lyric = document.querySelector('#media-lyric');
  let options = {...settings}, media = {}, timeline = {}, lines = [], timer = 0;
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
      if (cover.getAttribute('src') !== image) {cover.hidden = true; cover.src = image;}
      else cover.hidden = !cover.complete || !cover.naturalWidth;
    } else { cover.removeAttribute('src'); cover.hidden = true; }
    title.textContent = media.title || '';
    artist.textContent = [media.artist,media.album].filter(Boolean).join(' · ');
    artist.hidden = !artist.textContent;
    text.hidden = !options.showNowPlaying || !media.title;
    track.hidden = cover.hidden && text.hidden;
    window.museAmbient.setArtwork(media.cover || '');
    measureMedia();
  }
  function paintLyrics() {
    clearTimeout(timer); timer = 0;
    let words = '';
    if (options.showLyrics && lines.length && Number.isFinite(timeline.position)) {
      const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
      const position = Math.max(0, Math.min(timeline.duration || Infinity, timeline.position + (performance.now() - timeline.received) / 1000 * rate)) + options.lyricsOffsetMs / 1000;
      let first = 0, last = lines.length;
      while (first < last) {const mid = (first + last) >>> 1; if (lines[mid].time <= position) first = mid + 1; else last = mid;}
      words = lines[first - 1]?.words || '';
      const upcoming = lines[first];
      if (rate > 0 && upcoming && upcoming.time <= (timeline.duration || Infinity) + options.lyricsOffsetMs / 1000)
        timer = setTimeout(paintLyrics, Math.max(16, Math.min(2147483647, (upcoming.time - position) * 1000 / rate)));
    }
    if (lyric.textContent !== words) lyric.textContent = words;
    lyric.hidden = !words;
    measureMedia();
  }
  function receive(data) {
    if (data?.version !== 1) return;
    if (data.type === 'media') {media = data; lines = parseLrc(data.lyrics || ''); timeline = {}; paintMedia();}
    else if (data.type === 'mediaPosition') timeline = {...data,received:performance.now()};
    else return;
    paintLyrics();
  }
  cover.addEventListener('load', paintMedia);
  cover.addEventListener('error', () => {cover.hidden = true; track.hidden = text.hidden; measureMedia();});
  window.addEventListener('muse:settings', event => {options = {...event.detail}; paintMedia(); paintLyrics();});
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
