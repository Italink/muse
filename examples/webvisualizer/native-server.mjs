import fs from 'node:fs';
import path from 'node:path';
import {spawn, execFile} from 'node:child_process';
import {promisify} from 'node:util';
import {fileURLToPath} from 'node:url';

const execute = promisify(execFile);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const children = new Set();
process.once('exit', () => {for (const child of children) child.kill();});

export class NativeBridge {
  constructor({nativeBridgePath, nativeAutoStart = false} = {}) {
    this.executable = nativeBridgePath ?? process.env.SPECTRUM_NATIVE_BRIDGE ?? path.join(root, 'build/web-native/SpectrumWebBridge.exe');
    this.autoStart = nativeAutoStart;
    this.connections = new Set();
    this.processes = new Set();
    this.sessions = new Map();
  }
  available() {return process.platform === 'win32' && fs.existsSync(this.executable);}
  json(response, status, value) {
    response.writeHead(status, {'Content-Type':'application/json; charset=utf-8','Cache-Control':'no-store'});
    response.end(JSON.stringify(value));
  }
  async handle(request, response, url) {
    if (!url.pathname.startsWith('/native/')) return false;
    const expectedPort = request.socket.localPort;
    const hosts = [`127.0.0.1:${expectedPort}`, `localhost:${expectedPort}`];
    const host = request.headers.host;
    if (!hosts.includes(host) || (request.headers.origin && request.headers.origin !== `http://${host}`) ||
        request.headers['sec-fetch-site'] === 'cross-site') {
      this.json(response, 403, {error:'Native capture is available only to the local page'}); return true;
    }
    if (url.pathname === '/native/control' && request.method === 'POST') {
      let body='';
      for await (const chunk of request) {
        body+=chunk;
        if(body.length>4096){this.json(response,413,{error:'Control message too large'});return true;}
      }
      let command;
      try {command=JSON.parse(body);} catch {this.json(response,400,{error:'Invalid control message'});return true;}
      if(!command||typeof command!=='object'){this.json(response,400,{error:'Invalid control message'});return true;}
      const child=this.sessions.get(command.client);
      if(command.action!=='lyrics-retry'){this.json(response,400,{error:'Unknown control action'});return true;}
      if(!child||!child.stdin.writable){this.json(response,409,{error:'Capture connection is not active'});return true;}
      child.stdin.write('lyrics-retry\n');this.json(response,200,{ok:true});return true;
    }
    if (request.method !== 'GET') {this.json(response,405,{error:'Use GET'}); return true;}
    if (url.pathname === '/native/status') {
      this.json(response,200,{available:this.available(),autoStart:this.autoStart,backend:'muse C++',media:true,stems:true});
      return true;
    }
    if (!this.available()) {this.json(response,503,{error:'Run examples/webvisualizer/build-native.ps1 first'}); return true;}
    if (url.pathname === '/native/devices') {
      try {
        const {stdout} = await execute(this.executable,['--devices'],{windowsHide:true,timeout:5000,maxBuffer:1024*1024,encoding:'utf8'});
        this.json(response,200,JSON.parse(stdout));
      } catch (error) {this.json(response,503,{error:error.message});}
      return true;
    }
    if (url.pathname !== '/native/stream') {this.json(response,404,{error:'Not found'}); return true;}
    if (this.connections.size >= 8) {this.json(response,429,{error:'Too many local capture clients'}); return true;}
    const device = url.searchParams.get('device') ?? '';
    const client = url.searchParams.get('client');
    if(!client||!/^[0-9a-f-]{36}$/i.test(client)||this.sessions.has(client)){this.json(response,400,{error:'Invalid capture client'});return true;}
    if (device.length > 2048) {this.json(response,400,{error:'Invalid output device'}); return true;}
    response.writeHead(200, {'Content-Type':'text/event-stream; charset=utf-8','Cache-Control':'no-store',Connection:'keep-alive'});
    response.flushHeaders();
    const child = spawn(this.executable,['--capture',device],{windowsHide:true,stdio:['pipe','pipe','pipe']});
    children.add(child);
    this.processes.add(child);
    this.sessions.set(client,child);
    let buffer = '', diagnostics = '', closed = false, sawError = false;
    const stop = () => {
      if (closed) return;
      closed = true; this.connections.delete(stop);this.sessions.delete(client);
      if (child.stdin.writable) child.stdin.end('stop\n');
      const timer = setTimeout(()=>child.kill(),1500); timer.unref();
      child.once('close',()=>clearTimeout(timer));
    };
    const send = value => {
      if (closed || response.destroyed) return;
      if (response.writableLength > 512*1024) {response.destroy(); stop(); return;}
      response.write(`data: ${JSON.stringify(value)}\n\n`);
    };
    this.connections.add(stop);
    child.stdout.setEncoding('utf8'); child.stderr.setEncoding('utf8');
    child.stderr.on('data',value=>{diagnostics=(diagnostics+value).slice(-2048);});
    child.stdin.on('error',()=>{});
    child.stdout.on('data',chunk=>{
      buffer += chunk;
      if (buffer.length > 8*1024*1024) {send({type:'error',message:'Native message exceeded the limit'});stop();response.end();return;}
      let index;
      while ((index=buffer.indexOf('\n'))>=0) {
        const line=buffer.slice(0,index).trim(); buffer=buffer.slice(index+1);
        if (!line) continue;
        try {const value=JSON.parse(line);if(value.type==='error')sawError=true;send(value);}
        catch {sawError=true;send({type:'error',message:'Invalid message from the native capture process'});stop();response.end();return;}
      }
    });
    child.once('error',error=>{sawError=true;send({type:'error',message:error.message});stop();response.end();});
    child.once('close',code=>{
      children.delete(child);
      this.processes.delete(child);
      if (!closed && !sawError) send({type:'error',message:diagnostics.trim() || `Native capture disconnected (${code})`});
      stop(); response.end();
    });
    response.once('close',stop);
    return true;
  }
  close() {for (const stop of [...this.connections]) stop();}
}
