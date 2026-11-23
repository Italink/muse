export function connectNative({deviceId,onFrame,onMedia,onError}) {
  const url = new URL('/native/stream',location.href);
  url.searchParams.set('device',deviceId);
  const client=crypto.randomUUID();url.searchParams.set('client',client);
  const source = new EventSource(url);
  let closed = false, ready = false;
  const close = () => {if(closed)return;closed=true;clearTimeout(timeout);source.close();};
  const fail = message => {if(closed)return;close();onError(new Error(message));};
  const timeout = setTimeout(()=>fail('C++ 采集连接超时，请确认输出设备可用。'),15000);
  source.onmessage = event => {
    if (closed) return;
    try {
      const value=JSON.parse(event.data);
      if(value.type==='error'){fail(`C++ 采集失败：${value.message}`);return;}
      if(value.type==='frame') {
        if(value.frame.error){fail(`输出设备不可用：${value.frame.error}`);return;}
        if(!ready){ready=true;clearTimeout(timeout);}
        onFrame(value.frame);
      }
      if(value.type==='media')onMedia(value.media);
    } catch(error){fail(error.message);}
  };
  source.onerror = () => fail('本地采集连接已断开，请确认网页服务仍在运行后重新连接。');
  return {close,async retryLyrics(){
    const result=await fetch('/native/control',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({client,action:'lyrics-retry'})});
    if(!result.ok)throw new Error('无法重试歌词，请确认系统输出仍在连接。');
  }};
}
