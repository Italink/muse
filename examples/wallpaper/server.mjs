import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import {execFile} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {NativeBridge} from './native-server.mjs';

const wallpaperRoot = path.dirname(fileURLToPath(import.meta.url));
export const repoRoot = path.resolve(wallpaperRoot, '../..');
const wallpaperPath = '/wallpaper/';
const assets = new Set([
  'index.html', 'style.css', 'app.mjs', 'audio-session.mjs', 'audio-frame.mjs',
  'native-source.mjs', 'now-playing.mjs', 'renderer.mjs', 'zippy-zaps.frag',
]);
const types = {
  '.html': 'text/html; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.frag': 'text/plain; charset=utf-8',
};

export function createServer(port = 8765, options = {}) {
  return new Promise((resolve, reject) => {
    const native = options.nativeBridge ?? new NativeBridge(options);
    const server = http.createServer((request, response) => {
      let url;
      try {
        url = new URL(request.url, 'http://localhost');
      } catch {
        response.writeHead(400).end();
        return;
      }

      if (url.pathname.startsWith('/native/')) {
        native.handle(request, response, url).catch(error => {
          if (!response.headersSent) {
            response.writeHead(500, {'Content-Type': 'application/json'});
          }
          response.end(JSON.stringify({error: error.message}));
        });
        return;
      }

      if (!['GET', 'HEAD'].includes(request.method)) {
        response.writeHead(405).end();
        return;
      }

      const pathname = url.pathname;
      if (['/', '/wallpaper', '/visualizer', '/visualizer/'].includes(pathname)) {
        response.writeHead(302, {Location: wallpaperPath}).end();
        return;
      }
      const name = pathname === wallpaperPath ? 'index.html' : pathname.slice(wallpaperPath.length);
      if (!pathname.startsWith(wallpaperPath) || !assets.has(name)) {
        response.writeHead(404).end('Not found');
        return;
      }

      const file = path.join(wallpaperRoot, name);
      fs.readFile(file, (error, body) => {
        if (error) {
          response.writeHead(404).end('Not found');
          return;
        }
        response.writeHead(200, {
          'Content-Type': types[path.extname(name)],
          'Cache-Control': 'no-store',
          'Content-Length': body.length,
        });
        response.end(request.method === 'HEAD' ? undefined : body);
      });
    });
    server.on('error', reject);
    server.on('close', () => native.close());
    server.listen(port, '127.0.0.1', () => resolve(server));
  });
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const openBrowser = process.argv[2] === '--open';
  const options = {nativeAutoStart: true};
  const server = await createServer(openBrowser ? 8765 : Number(process.argv[2] ?? 8765), options)
    .catch(error => {
      if (openBrowser && error.code === 'EADDRINUSE') return createServer(0, options);
      throw error;
    });
  const url = 'http://127.0.0.1:' + server.address().port + wallpaperPath;
  console.log('Muse Wallpaper: ' + url);
  if (openBrowser) {
    console.log('Press Ctrl+C to stop.');
    execFile('rundll32.exe', ['url.dll,FileProtocolHandler', url], error => {
      if (error) console.error('Open this address in your browser: ' + url);
    });
  }
}
