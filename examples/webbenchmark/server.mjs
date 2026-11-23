import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {NativeBridge} from '../webvisualizer/native-server.mjs';

export const demoRoot = path.dirname(fileURLToPath(import.meta.url));
export const repoRoot = path.resolve(demoRoot, '../..');
export const buildRoot = path.join(repoRoot, 'build/web-benchmark');
const visualizerRoot = path.join(repoRoot, 'examples/webvisualizer');
const types = {'.html':'text/html; charset=utf-8','.mjs':'text/javascript; charset=utf-8',
  '.wasm':'application/wasm','.json':'application/json','.png':'image/png','.f32':'application/octet-stream',
  '.css':'text/css; charset=utf-8','.frag':'text/plain; charset=utf-8'};

export function createServer(port = 8765, options = {}) {
  return new Promise((resolve, reject) => {
    const native = options.nativeBridge ?? new NativeBridge(options);
    const server = http.createServer((request, response) => {
      let url;
      try {url = new URL(request.url, 'http://localhost');}
      catch {response.writeHead(400).end(); return;}
      if (url.pathname.startsWith('/native/')) {
        native.handle(request,response,url).catch(error=>{
          if (!response.headersSent) response.writeHead(500,{'Content-Type':'application/json'});
          response.end(JSON.stringify({error:error.message}));
        });
        return;
      }
      if (!['GET','HEAD'].includes(request.method)) {response.writeHead(405).end(); return;}
      let name;
      try { name = decodeURIComponent(new URL(request.url, 'http://localhost').pathname); }
      catch {response.writeHead(400).end(); return;}
      if (name === '/visualizer') {response.writeHead(302, {Location: '/visualizer/'}).end(); return;}
      if (name === '/benchmark-results.json') {
        const report = path.join(repoRoot, 'docs/research/experiments/web-audio-benchmark-results.json');
        try {const body=fs.readFileSync(report);response.writeHead(200,{'Content-Type':'application/json','Cache-Control':'no-store'}).end(body);}
        catch {response.writeHead(404).end('No benchmark report');}
        return;
      }
      const visualizer = name.startsWith('/visualizer/');
      const root = visualizer ? visualizerRoot : name.startsWith('/assets/') || name.startsWith('/fixtures/') ? buildRoot : demoRoot;
      if (visualizer) name = name.slice('/visualizer'.length);
      const file = path.resolve(root, '.' + (name === '/' ? '/index.html' : name));
      if (!file.startsWith(root + path.sep)) {response.writeHead(403).end(); return;}
      fs.stat(file, (error, stat) => {
        if (error || !stat.isFile()) {response.writeHead(404).end('Not found'); return;}
        response.writeHead(200, {'Content-Type': types[path.extname(file)] ?? 'application/octet-stream',
          'Cache-Control':'no-store', 'Cross-Origin-Opener-Policy':'same-origin',
          'Cross-Origin-Embedder-Policy':'require-corp','Content-Length':stat.size});
        if (request.method === 'HEAD') response.end();
        else fs.createReadStream(file).pipe(response);
      });
    });
    server.on('error', reject);
    server.on('close',()=>native.close());
    server.listen(port, '127.0.0.1', () => resolve(server));
  });
}
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const server = await createServer(Number(process.argv[2] ?? 8765), {nativeAutoStart:true});
  console.log(`muse Web: http://127.0.0.1:${server.address().port}`);
}
