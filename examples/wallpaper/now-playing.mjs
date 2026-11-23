const element = id => document.getElementById(id);

export class NowPlayingView {
  constructor() {this.media = null; this.active = false; this.signature = '';}
  setActive(active) {
    if (active && !this.active) this.receive({trackKey: '', available: false, cover: '', lyrics: {status: 'loading', lines: []}});
    this.active = active;
    if (!active) {
      this.receive({trackKey: '', available: false, cover: '', lyrics: {status: 'missing', lines: []}});
      this.media = null; this.signature = '';
      element('lyric-lines').hidden = element('lyric-plain').hidden = true;
    }
  }
  receive(patch) {
    if (!this.media || this.media.trackKey !== patch.trackKey) this.media = {cover: '', lyrics: {status: 'loading', lines: []}};
    this.media = {...this.media, ...patch, receivedAt: performance.now() / 1000};
    const media = this.media;
    element('media-title').textContent = media.available ? media.title || '' : '';
    element('media-artist').textContent = media.available ? media.artist || '' : '';
    const image = element('media-cover');
    const valid = media.available && /^data:image\/png;base64,[A-Za-z0-9+/=]+$/.test(media.cover || '');
    image.hidden = !valid; element('media-cover-placeholder').hidden = valid;
    if (valid) {if (image.getAttribute('src') !== media.cover) image.src = media.cover;}
    else image.removeAttribute('src');
    this.signature = '';
  }
  draw(now) {
    if (!this.active || !this.media) return;
    const media = this.media, lyrics = media.lyrics || {lines: []};
    element('now-playing').dataset.lyricsStatus = lyrics.status || 'missing';
    const valid = media.available && media.timelineValid && Number.isFinite(media.position);
    const position = valid ? Math.min(media.duration > 0 ? media.duration : Infinity,
      media.position + (media.playing ? Math.max(0, now - media.receivedAt) * (media.rate || 1) : 0)) : 0;
    const lines = Array.isArray(lyrics.lines) ? lyrics.lines : [];
    let index = -1;
    if (valid && lyrics.status === 'timed') {
      let low = 0, high = lines.length;
      while (low < high) {const middle = (low + high) >> 1; if (lines[middle].seconds <= position) low = middle + 1; else high = middle;}
      index = low - 1;
    }
    const signature = JSON.stringify([media.trackKey, media.available, lyrics.status, index, valid]);
    if (signature === this.signature) return;
    this.signature = signature;
    const timed = valid && lyrics.status === 'timed';
    element('lyric-lines').hidden = !timed;
    if (timed) {
      element('lyric-previous').textContent = lines[index - 1]?.text || '';
      element('lyric-current').textContent = lines[index]?.text || '';
      element('lyric-next').textContent = lines[index + 1]?.text || '';
    }
    const plain = media.available ? lyrics.plain || (lyrics.status === 'timed' ? lines.map(line => line.text).join('\n') : '') : '';
    element('lyric-plain').textContent = plain;
    element('lyric-plain').hidden = timed || !plain;
  }
}
