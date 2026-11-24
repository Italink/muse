const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const source = path.resolve(__dirname, '../wallpapers/spectrum-bars/wallpaper.js');
const frameMs = 1000 / 120;

function runPulse() {
    let paint;
    let receive;
    let now = 0;
    const rects = [];
    const context = {
        clearRect() { rects.length = 0; },
        fillRect(x, y, width, height) { rects.push({ x, y, width, height }); },
    };
    const canvas = { clientWidth: 640, clientHeight: 360, getContext: () => context };
    const webview = {
        addEventListener: (_, listener) => { receive = listener; },
        postMessage() {},
    };
    const sandbox = vm.createContext({
        document: { querySelector: () => canvas },
        window: { chrome: { webview }, addEventListener() {} },
        location: { search: '' },
        URLSearchParams,
        performance: { now: () => now },
        requestAnimationFrame: callback => { paint = callback; },
    });
    vm.runInContext(fs.readFileSync(source, 'utf8'), sandbox);
    assert.equal(vm.runInContext('barCount', sandbox), 256);

    function frame(index, level) {
        now = index * frameMs;
        if (level !== undefined) {
            const bands = Array(256).fill(0);
            bands[50] = level;
            receive({ data: { version: 1, type: 'audio', streamId: 'test', bands } });
        }
        paint(now);
        return rects.map(rect => rect.height / (canvas.height * 0.72));
    }

    frame(0, 0);
    const attack = frame(1, 0.75);
    const release = frame(2, 0.1);
    const silence = frame(3, 0);
    return { attack, release, silence };
}

const result = runPulse();
assert.deepEqual(result.attack, [0.75], 'The first display frame must show the exact transient');
assert.deepEqual(result.release, [0.1], 'A falling band must follow the Engine frame directly');
assert.deepEqual(result.silence, [], 'Silent bands must leave no drawn bars');
console.log(result);
