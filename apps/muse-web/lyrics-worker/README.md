# muse Web 可选歌词代理（Cloudflare Workers）

纯静态 GitHub Pages 受浏览器 CORS 限制，默认仅直连开放的 LRCLIB 歌词接口。如需在 Web 版中同时支持 **QQ 音乐** 与 **网易云音乐** 逐行同步歌词，可将同目录 [`worker.js`](worker.js) 免费部署到 Cloudflare Workers（免费额度每天 10 万次请求）。

## 3 步部署

1. 登录 [Cloudflare Dashboard](https://dash.cloudflare.com/) → **Workers & Pages** → **Create Worker**。
2. 将 [`worker.js`](worker.js) 的完整内容粘贴替换默认代码并点击 **Deploy**。
3. 在 Worker 的 **Settings → Variables and Secrets** 中添加环境变量：
   - 名称：`ALLOWED_ORIGINS`
   - 值：`https://<你的用户名>.github.io,http://127.0.0.1:8787`

## 在 muse Web 中使用

- 打开 `muse Web` 侧边栏 → **音频歌词** → 展开 **「自定义歌词代理（QQ 音乐 / 网易云）」**，填入你的 Worker URL（例如 `https://muse-lyrics.<your-name>.workers.dev`），自动保存在浏览器本地；
- 或在页面 URL 中传入 `?lyricsProxy=https://muse-lyrics.<your-name>.workers.dev`；
- 也可在部署 GitHub Pages 前，将默认代理地址配置到 `apps/muse-web/catalog.json` 的 `lyricsProxy` 字段中。

> 说明：QQ 音乐与网易云音乐接口属于第三方公开页面接口，仅供个人学习与实时展示歌词，请自行遵守对应平台服务条款。
