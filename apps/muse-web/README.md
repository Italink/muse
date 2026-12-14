# muse Web

`muse Web` 是 `muse` 的纯浏览器宿主版本，直接复用仓库内全部符合 `Wallpaper Package v1` 契约的壁纸包（`wallpapers/aurora-night/`、`wallpapers/rain-glass/`、`wallpapers/spectrum-bars/`），无需修改壁纸源码，可一键部署到 GitHub Pages。

## 核心能力

- **统一壁纸宿主**：通过同源 `window.muse` 桥接加载任意 `Wallpaper Package v1` 壁纸，支持在 Studio 面板中实时切换壁纸。
- **Manifest 自动参数面板**：复用 `settings-tree.js` 树形与条件显隐语义，按当前壁纸的 `wallpaper.json` 自动生成参数控件并持久化到 `localStorage`。
- **本地优先音频引擎**：
  - 默认内置合成律动演示，打开即呈现完整动效；
  - 点击或拖放本地音频（MP3 / WAV / OGG / FLAC / M4A），通过 `AudioWorklet` + 独立 `Web Worker` 运行由 C++ 源码直接通过 Emscripten 编译的 **`muse-dsp.wasm`**（WASM SIMD128，`engine/muse/Analysis.cpp` + `RhythmTracker.cpp` 单份源码），以 256 采样步进（187.5 Hz）输出与桌面版一致的 256 频带频谱与节奏脉冲；
  - 自动解析 MP3 ID3v2 标题 / 歌手 / 封面 / 内嵌 `USLT` 歌词与文件名，支持拖放 `.lrc` 同步歌词或按需通过开放的 LRCLIB 接口匹配同步歌词；如需同时支持 **QQ 音乐与网易云音乐**，可自部署同目录的 [Cloudflare Worker 歌词代理](lyrics-worker/README.md)；
  - 支持在桌面 Chrome / Edge 中通过浏览器授权捕获标签页或系统音频（`getDisplayMedia`）以及麦克风输入。
- **浏览器端离线视频导出**：
  - 支持 WebCodecs（H.264 + AAC）的现代浏览器走确定性离线逐帧渲染，封装为 `faststart` 标准 `.mp4` 下载（支持 720p / 1080p、30 / 60 FPS 与自定义时间片段）；
  - 不支持 WebCodecs 的浏览器自动降级为 `MediaRecorder` 合成导出。

## 从 C++ 源码重建 WASM 核心

`apps/muse-web/wasm/muse-dsp.wasm` 由仓库 C++ 核心直接编译（`engine/muse/Analysis.cpp`、`RhythmTracker.cpp`、`ToneKernelWasmSimd.cpp` 与 `wasm/MuseWasmBridge.cpp`），GitHub Actions 部署时也会自动从源码重新编译：

```powershell
# Windows（需安装 Emscripten SDK，或位于 build\emsdk）
powershell -ExecutionPolicy Bypass -File tools\build-wasm.ps1

# Linux / macOS
bash tools/build-wasm.sh
```

## 本地预览

在仓库根目录启动任意静态 HTTP 服务即可预览（自动识别开发期 `../../wallpapers/` 路径与 GitHub Pages 部署后的 `./wallpapers/` 路径）：

```powershell
python -m http.server 8787
```

在浏览器中打开 <http://127.0.0.1:8787/apps/muse-web/>（可通过 `?wallpaper=aurora-night`、`?wallpaper=rain-glass` 或 `?wallpaper=spectrum-bars` 指定默认壁纸）。

## 部署到 GitHub Pages

工作流位于 [`.github/workflows/pages.yml`](../../.github/workflows/pages.yml)：

1. 将仓库切换为 **Public**（或使用支持私有库 Pages 的 GitHub 计划）；
2. 在 GitHub 仓库 `Settings → Pages → Build and deployment → Source` 中选择 **GitHub Actions**；
3. 推送 `main` 或手动触发 `Deploy muse Web to GitHub Pages` 工作流，即可发布至 `https://<owner>.github.io/<repo>/`。

## 与 Windows 桌面版（`apps/muse/`）的区别

| 能力 | muse Web（纯浏览器） | muse Desktop（Windows Qt + C++） |
| --- | --- | --- |
| 壁纸包与 `wallpaper.json` 参数 | 共享同一套 `wallpapers/` | 共享同一套 `wallpapers/` |
| 音频频谱与节奏引擎 | 同一份 C++ 源码编译为 WASM SIMD128（`AudioWorklet` + `Worker`） | 原生 C++（FFTW3 + AVX2） |
| 系统全局音频 | 需手动授权标签页/系统音频捕获 | WASAPI Loopback 后台自动静默采集 |
| 播放器曲名 / 封面 / 自动歌词 | ID3 标签 + 本地 `.lrc` / LRCLIB | 原生 WinRT GSMTC 自动识别系统播放器 |
| Windows 桌面壁纸挂载与透明挂件 | 不支持（浏览器标签页内全屏运行） | 支持（含全屏自动暂停与开机自启） |
| 实时四轨分离（Stems）与本机 MCP | 不支持 | 原生 C++ / DirectML 四轨分离 + 本机 MCP |
| 离线视频导出 | 浏览器本地 WebCodecs MP4 / MediaRecorder | 多 Worker 并行离屏渲染 + 本地 `ffmpeg` |
