// Optional Cloudflare Worker lyrics proxy for muse Web (QQ Music + NetEase Cloud Music).
// Deploy on Cloudflare Workers and set ALLOWED_ORIGINS (e.g. "https://<user>.github.io,http://127.0.0.1:8787").

function decodeHtmlEntities(text) {
  return String(text || '')
    .replace(/&apos;|&#39;/g, "'")
    .replace(/&quot;|&#34;/g, '"')
    .replace(/&lt;|&#60;/g, '<')
    .replace(/&gt;|&#62;/g, '>')
    .replace(/&nbsp;/g, ' ')
    .replace(/&amp;/g, '&');
}

function hasTimedLyrics(text) {
  return /\[\d{1,2}:\d{2}(?:\.\d{1,3})?\]/.test(String(text || ''));
}

function scoreSong(title, artist, duration, targetTitle, targetArtist, targetDur) {
  let score = 0;
  const t = String(title || '').toLowerCase().trim();
  const a = String(artist || '').toLowerCase().replace(/\s+/g, '');
  const tt = String(targetTitle || '').toLowerCase().trim();
  const ta = String(targetArtist || '').toLowerCase().replace(/\s+/g, '');
  if (t === tt) score += 50;
  else if (t.includes(tt) || tt.includes(t)) score += 25;
  if (ta) {
    if (a === ta) score += 45;
    else if (a.includes(ta) || ta.includes(a)) score += 25;
  }
  if (targetDur > 0 && duration > 0) {
    score += Math.max(0, 35 - Math.abs(duration - targetDur) * 0.6);
  }
  return score;
}

async function searchQQMusic(title, artist, targetDur) {
  const keywords = artist ? `${title} ${artist}` : title;
  const key = 'music.search.SearchCgiService.DoSearchForQQMusicMobile';
  const payload = {
    comm: {ct: '11', v: '20080508', tmeLoginType: '0', tmeLoginMethod: '0'},
    [key]: {
      module: 'music.search.SearchCgiService',
      method: 'DoSearchForQQMusicMobile',
      param: {query: keywords, search_type: 0, page_num: 1, num_per_page: 8, grp: 1}
    }
  };
  const headers = {
    'Content-Type': 'application/json',
    'Referer': 'https://y.qq.com/',
    'User-Agent': 'Mozilla/5.0'
  };
  const res = await fetch('https://u6.y.qq.com/cgi-bin/musicu.fcg', {
    method: 'POST',
    headers,
    body: JSON.stringify(payload)
  });
  if (!res.ok) return [];
  const json = await res.json();
  const body = json?.[key]?.data?.body;
  const rawList = Array.isArray(body?.item_song) && body.item_song.length
    ? body.item_song
    : (Array.isArray(body?.song?.list) ? body.song.list : []);

  const candidates = [];
  const collect = song => {
    const mid = song?.mid;
    if (!mid) return;
    const singer = Array.isArray(song.singer) ? song.singer.map(s => s?.name).filter(Boolean).join(' / ') : '';
    const dur = Number(song.interval || 0);
    candidates.push({
      mid,
      trackName: song.title || song.name || title,
      artistName: singer,
      duration: dur,
      score: scoreSong(song.title || song.name, singer, dur, title, artist, targetDur)
    });
  };
  for (const s of rawList) {
    collect(s);
    if (Array.isArray(s?.grp)) s.grp.forEach(collect);
  }
  candidates.sort((a, b) => b.score - a.score);

  const out = [];
  for (const c of candidates.slice(0, 3)) {
    try {
      const lrcRes = await fetch(
        `https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg?songmid=${encodeURIComponent(c.mid)}&format=json&nobase64=1&g_tk=5381`,
        {headers: {'Referer': 'https://y.qq.com/', 'User-Agent': 'Mozilla/5.0'}}
      );
      if (!lrcRes.ok) continue;
      const lrcJson = await lrcRes.json();
      const text = decodeHtmlEntities(lrcJson?.lyric || '');
      if (hasTimedLyrics(text)) {
        out.push({
          id: `qq:${c.mid}`,
          source: 'QQ 音乐',
          trackName: c.trackName,
          artistName: c.artistName,
          duration: c.duration,
          syncedLyrics: text
        });
      }
    } catch {
      // Ignore individual track fetch failure
    }
  }
  return out;
}

async function searchNetease(title, artist, targetDur) {
  const keywords = artist ? `${title} ${artist}` : title;
  const headers = {
    'Referer': 'https://music.163.com/',
    'User-Agent': 'Mozilla/5.0'
  };
  let json = null;
  try {
    const res = await fetch(
      `https://music.163.com/api/search/get?type=1&limit=8&offset=0&s=${encodeURIComponent(keywords)}`,
      {headers}
    );
    if (res.ok) json = await res.json();
  } catch {}

  if (!json || json.code !== 200) {
    try {
      const res = await fetch('https://music.163.com/api/cloudsearch/pc', {
        method: 'POST',
        headers: {...headers, 'Content-Type': 'application/x-www-form-urlencoded'},
        body: `type=1&limit=8&offset=0&s=${encodeURIComponent(keywords)}`
      });
      if (res.ok) json = await res.json();
    } catch {}
  }

  const songs = Array.isArray(json?.result?.songs) ? json.result.songs : [];
  const candidates = songs.map(s => {
    const artists = Array.isArray(s.artists || s.ar) ? (s.artists || s.ar).map(a => a?.name).filter(Boolean).join(' / ') : '';
    const dur = Math.round(Number(s.duration || s.dt || 0) / 1000);
    return {
      id: s.id,
      trackName: s.name || title,
      artistName: artists,
      duration: dur,
      score: scoreSong(s.name, artists, dur, title, artist, targetDur)
    };
  }).filter(c => c.id > 0);
  candidates.sort((a, b) => b.score - a.score);

  const out = [];
  for (const c of candidates.slice(0, 3)) {
    try {
      const lrcRes = await fetch(
        `https://music.163.com/api/song/lyric?lv=-1&kv=-1&tv=-1&id=${encodeURIComponent(String(c.id))}`,
        {headers}
      );
      if (!lrcRes.ok) continue;
      const lrcJson = await lrcRes.json();
      const text = String(lrcJson?.lrc?.lyric || '');
      if (hasTimedLyrics(text)) {
        out.push({
          id: `netease:${c.id}`,
          source: '网易云',
          trackName: c.trackName,
          artistName: c.artistName,
          duration: c.duration,
          syncedLyrics: text
        });
      }
    } catch {
      // Ignore individual track fetch failure
    }
  }
  return out;
}

function corsHeaders(request, env) {
  const origin = request.headers.get('Origin') || '';
  const allowed = String(env?.ALLOWED_ORIGINS || '*').split(',').map(s => s.trim()).filter(Boolean);
  let allowOrigin = '*';
  if (!allowed.includes('*')) {
    allowOrigin = allowed.includes(origin) ? origin : allowed[0] || '';
  }
  return {
    'Access-Control-Allow-Origin': allowOrigin,
    'Access-Control-Allow-Methods': 'GET, OPTIONS',
    'Access-Control-Allow-Headers': 'Content-Type',
    'Vary': 'Origin',
    'Content-Type': 'application/json; charset=utf-8'
  };
}

export default {
  async fetch(request, env) {
    const headers = corsHeaders(request, env);
    if (request.method === 'OPTIONS') {
      return new Response(null, {status: 204, headers});
    }
    if (request.method !== 'GET') {
      return new Response(JSON.stringify({error: 'Method not allowed'}), {status: 405, headers});
    }

    const url = new URL(request.url);
    const title = (url.searchParams.get('title') || '').trim().slice(0, 120);
    const artist = (url.searchParams.get('artist') || '').trim().slice(0, 120);
    const duration = Number(url.searchParams.get('duration') || 0);
    if (!title) {
      return new Response(JSON.stringify({items: []}), {status: 200, headers});
    }

    const [qqItems, neItems] = await Promise.all([
      searchQQMusic(title, artist, duration).catch(() => []),
      searchNetease(title, artist, duration).catch(() => [])
    ]);

    const items = [...qqItems, ...neItems].sort(
      (a, b) => scoreSong(b.trackName, b.artistName, b.duration, title, artist, duration) -
                scoreSong(a.trackName, a.artistName, a.duration, title, artist, duration)
    );
    return new Response(JSON.stringify({items}), {status: 200, headers});
  }
};
