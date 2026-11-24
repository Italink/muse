const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const nodes = new Map();
let receive;
let paint;
let now = 0;
const webview = { addEventListener(_, listener) { receive = listener; } };
const source = path.resolve(__dirname, '../wallpapers/spectrum-bars/now-playing.js');
vm.runInNewContext(fs.readFileSync(source, 'utf8'), {
    document: {
        querySelector(id) {
            const node = {
                hidden: true,
                textContent: '',
                getAttribute() { return this.src; },
                removeAttribute() { delete this.src; },
                addEventListener() {},
            };
            nodes.set(id, node);
            return node;
        },
    },
    window: { chrome: { webview } },
    performance: { now: () => now },
    setInterval(callback) { paint = callback; },
});

const post = data => receive({ data: { version: 1, ...data } });
const cover = 'data:image/png;base64,ZmFrZQ==';
post({type: 'media', title: 'Track', artist: 'Artist', album: 'Album', cover,
    lyrics: '[offset:+250]\n[00:01.00]First\n[00:03.00]Second\n[00:05.00]'});
assert.equal(nodes.get('#media-cover').src, cover);
assert.equal(nodes.get('#media-title').textContent, 'Track');
assert.equal(nodes.get('#media-artist').textContent, 'Artist · Album');

const lyric = nodes.get('#media-lyric');
post({ type: 'mediaPosition', position: 1, playing: true, duration: 60, rate: 1 });
assert(lyric.hidden);
now = 300;
paint();
assert.equal(lyric.textContent, 'First');
post({ type: 'mediaPosition', position: 4, playing: false, duration: 60, rate: 1 });
now = 3000;
paint();
assert.equal(lyric.textContent, 'Second');
post({ type: 'mediaPosition', position: 5.5, playing: false, duration: 60, rate: 1 });
assert(lyric.hidden);
post({ type: 'media', title: 'Track without timed lyrics', lyrics: '', lyricsResolved: false });
assert(lyric.hidden);
assert.equal(lyric.textContent, '');
post({ type: 'media', title: 'Track without timed lyrics', lyrics: '', lyricsResolved: true });
assert(lyric.hidden);
assert.equal(lyric.textContent, '');
post({ type: 'settings', values: {showLyrics: false, showCover: false, showNowPlaying: false} });
assert(nodes.get('#media-track').hidden);
assert(lyric.hidden);
console.log('Media cover, LRC timing, empty lyrics and display toggles verified');
