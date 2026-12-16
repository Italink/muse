# 第三方依赖与授权声明

本项目自身代码按 **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** 发布，完整许可原文见仓库根目录 [`LICENSE`](../LICENSE)。选择 GPL-3.0-or-later 以同时满足静态链接 FFTW 3.3.9（`GPL-2.0-or-later`）与动态链接 Qt Framework 6.12.1（`LGPL-3.0-only` / `GPL-3.0-only`）的开源合规要求。

## 1. 核心引擎与宿主依赖

- **FFTW 3.3.9**（`GPL-2.0-or-later`）
  - 仓库保留当前 double、单线程 scalar 静态构建所用源码，配置与裁剪说明见 [`3rdparty/fftw3/README.md`](../3rdparty/fftw3/README.md)。数值实现未修改，完整授权与版权文件保存于 [`3rdparty/fftw3/COPYING`](../3rdparty/fftw3/COPYING)、[`COPYRIGHT`](../3rdparty/fftw3/COPYRIGHT) 与 [`AUTHORS`](../3rdparty/fftw3/AUTHORS)。
  - 上游完整源码归档见 <https://www.fftw.org/download.html>（版本 3.3.9）。CMake 安装产物保留在 `share/licenses/muse/`，Windows 预览包保留在 `licenses/`，对应源码包包含实际构建所用源码与构建脚本。
- **stb_vorbis v1.22**（`MIT` / Public Domain 双选）
  - 固定上游 commit、SHA256 与授权选择见 [`3rdparty/stb_vorbis/README.md`](../3rdparty/stb_vorbis/README.md)，许可原文位于 [`3rdparty/stb_vorbis/LICENSE`](../3rdparty/stb_vorbis/LICENSE)。
- **nlohmann/json 3.12.0**（`MIT`）
  - 用于 `apps/muse` 解析 Wallpaper / Widget Manifest、设置状态与 MCP 载荷；固定版本与 SHA256 见 [`3rdparty/nlohmann-json/README.md`](../3rdparty/nlohmann-json/README.md)，许可原文位于 [`3rdparty/nlohmann-json/LICENSE.MIT`](../3rdparty/nlohmann-json/LICENSE.MIT)。
- **Qt Framework 6.12.1**（`LGPL-3.0-only` / `GPL-2.0-only` / `GPL-3.0-only` 及内置第三方开源组件）
  - `muse` 桌面宿主动态链接官方 Qt 6.12.1 正式版并随发布包部署；Algorithm Console 可使用本机 Qt 6 构建。
  - Qt 主许可及 `qtbase` / `qtdeclarative` / `qtsvg` / `qtwebchannel` / `qtpositioning` SBOM 实际涉及的内置第三方库许可（含 IJG / libjpeg、libpng、Zlib、FreeType、PCRE2、HarfBuzz、Unicode 等）均保存于 [`3rdparty/qt-release/LICENSES/`](../3rdparty/qt-release/LICENSES/)，版本来源与源码入口见 [`3rdparty/qt-release/README.md`](../3rdparty/qt-release/README.md)。
  - Qt DLL 可在兼容 ABI 与对应授权条件下由用户替换。对外公开发行含 Qt / WebEngine 二进制的发行包时，应同时提供对应精确版本的 Qt 与 WebEngine 源码获取方式（源码归档或有效书面要约）。
- **Qt WebEngine 6.140.0 / Chromium**（`LGPL-3.0` / `GPL-3.0` / `LGPL-2.1` / `BSD-3-Clause` 等）
  - `muse` 桌面宿主动态链接与 Qt 6.12.1 匹配的 Qt WebEngine 6.140.0 Extension（build `202611110526`），随包部署 `QtWebEngineProcess.exe`、资源与 ICU 数据。
  - 同一构建官方文档包中的 125 项第三方归属声明与校验清单保存在 [`3rdparty/qt-release/WebEngine-Attributions/`](../3rdparty/qt-release/WebEngine-Attributions/index.html)（含内嵌的 Chromium、FFmpeg LGPL-2.1、WebKit LGPL-2.1、ICU 等许可全文）。

- **Emscripten Runtime / LLVM `libc++` / `musl`**（`MIT` / `NCSA` / `Apache-2.0 WITH LLVM-exception`）
  - `apps/muse-web/wasm/muse-dsp.wasm` 由本项目同一份 C++ 源码（`engine/muse/Analysis.cpp`、`RhythmTracker.cpp`、`ToneKernelWasmSimd.cpp` 与 `wasm/MuseWasmBridge.cpp`）通过 Emscripten（`tools/build-wasm.ps1` / `tools/build-wasm.sh`）编译生成，静态链接 Emscripten 胶水运行时、LLVM `libc++` 与 `musl` 子集。上述许可均与 `GPL-3.0-or-later` 兼容。

## 2. Windows 运行时与系统工具依赖

- **Microsoft Visual C++ Runtime**（Microsoft 专有许可）
  - 发行包随应用部署 app-local MSVC CRT DLL；用户也可安装官方 [Visual C++ x64 Redistributable](https://aka.ms/vc14/vc_redist.x64.exe)。
- **DirectX Shader Compiler 与 D3DCompiler（`d3dcompiler_47.dll`、`dxcompiler.dll`、`dxil.dll`）**
  - 由 `windeployqt` 随 Qt WebEngine / Qt Quick 渲染后端按需部署。`dxcompiler.dll` 源自 Microsoft DirectXShaderCompiler（UIUC / NCSA / Apache-2.0 with LLVM Exception），`d3dcompiler_47.dll` 与 `dxil.dll` 属于 Microsoft Windows SDK 可再分发组件（Microsoft 专有许可）。
- **Zstandard 1.5.7 与 ICU（仅源码自建 Qt 的 Algorithm Console 需要时）**
  - 官方 Qt 6.12.1 正式版 `muse` 包不依赖外部 `zstd.dll`。若本机源码构建的 Qt `Qt6Core.dll` 动态依赖 Zstandard 或 ICU，`tools/deploy-qt.ps1` 会递归收集相关 DLL，并随包附带 [`3rdparty/zstd-runtime/LICENSE`](../3rdparty/zstd-runtime/LICENSE)（BSD-3-Clause）及 Qt 源码树中的 `Unicode-3.0.txt` 等许可文件。
- **FFmpeg 9.1（`GyanD/codexffmpeg essentials_build`，`GPL-3.0`，随 Windows 应用发布携带）**
  - Windows 构建与发行包通过 `apps/muse/cmake/FetchFfmpeg.cmake` 从官方推荐 Windows 构建来源 `GyanD/codexffmpeg` 固定发布版 `9.1`（`https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.7z`，SHA256 `835b9a733445ba7a56a37a26cf7bde84e2f3ce7da2a8ec984276bb2abb1b922c`）获取并校验静态单文件 `ffmpeg.exe`，随应用部署至与 `muse.exe` 同级的根目录，供 Hub 视频导出与 MCP 离线渲染开箱即用。
  - `apps/muse/FfmpegMuxer.cpp` 优先调用随包携带的 `<appDir>/ffmpeg.exe`（仍支持 `<appDir>/tools/ffmpeg.exe`、`MUSE_FFMPEG_PATH` 与系统 `PATH` 覆盖）。完整 GPLv3 许可原文与构建配置/上游源码提交记录随发行包保留在 `licenses/FFmpeg/FFmpeg-LICENSE` 与 `licenses/FFmpeg/FFmpeg-README.txt`（CMake 安装产物保留在 `share/licenses/muse/FFmpeg/`）。
  - 对应 FFmpeg 上游源码提交记录于 `FFmpeg-README.txt`（`https://github.com/FFmpeg/FFmpeg/commit/74e4393595`）。对外公开发行含 `libx264` 等编码器的 FFmpeg 二进制时，请遵守 GPLv3 源码提供义务及所在司法辖区的编解码专利合规要求。

## 3. 可选 Stems 分轨模块依赖（`engine/musestems`）

- **ONNX Runtime DirectML 1.24.4**（`MIT`）与 **Microsoft DirectML 1.15.4**（Microsoft 专有许可）
  - 可选原生分轨模块在构建时从 NuGet 获取固定版本并校验 SHA256（见 `engine/musestems/native/cmake/FetchOnnxRuntime.cmake`），运行时通过 `LoadLibraryEx` 动态加载，不包含 Python / PyTorch 运行时。完整 `LICENSE` / `ThirdPartyNotices.txt` 随 `stems/runtime/licenses/` 保留。
  - **GPLv3 与专有 DirectML 合规说明**：由于本项目静态链接 FFTW 3.3.9，在严格 GPLv3 审查场景下，将专有 NuGet `DirectML.dll` 与 GPLv3 可执行文件捆绑分发可能存在许可证边界争议（相比依赖 Windows 10 1903+ 系统内置的 `System32\DirectML.dll`）。默认 `mix` 发行包不含 Stems 与 `DirectML.dll`；若公开分发 `stems` 发行包，请结合目标分发策略评估系统库加载或独立进程隔离方案。
- **SCNet**（`MIT`）
  - 官方源码固定为 `starrytong/SCNet@5d95bf96b19c3eede63248d171efeca8e3abb948`（©2024 starrytong，MIT）。作者在 [Issue #35 答复](https://github.com/starrytong/SCNet/issues/35#issuecomment-4999873539) 中确认预训练权重与 ONNX 导出再分发均可按 MIT 处理。完整原文与证据保存在 [`engine/musestems/native/licenses/`](../engine/musestems/native/licenses/)。
- **demixr/scnet-executorch**（`MIT`）
  - `engine/musestems/native/tools/export_scnet_core.py` 的实数 DFT 矩阵参考 `demixr/scnet-executorch@89f043bb...`（©2026 Demixr contributors，MIT），完整许可见 [`engine/musestems/native/licenses/demixr-export-LICENSE`](../engine/musestems/native/licenses/demixr-export-LICENSE)。
- **sevagh/demucs.onnx**（`MIT`）与 **HT-Demucs（仅本地研究）**
  - `engine/musestems/native/tools/export_demucs_core.py` 的 STFT/iSTFT 图外切分参考 `sevagh/demucs.onnx@81fa192e6fcc88e35e887f6e6ccce91227f4e6f5`（©2024 Sevag H，MIT），完整许可见 [`engine/musestems/native/licenses/sevagh-demucs-onnx-LICENSE`](../engine/musestems/native/licenses/sevagh-demucs-onnx-LICENSE)。
  - Demucs 代码为 MIT（[`DEMUCS-LICENSE`](../engine/musestems/native/licenses/DEMUCS-LICENSE)），但 HT-Demucs v4 预训练权重按作者声明仅限研究用途（[`DEMUCS-WEIGHTS-NOTICE.md`](../engine/musestems/native/licenses/DEMUCS-WEIGHTS-NOTICE.md)），`tools/StemBundle.ps1` 禁止将其打入用户发行包。

## 4. UI 图标、字体、Shader 与壁纸素材

- **Feather Icons**（`MIT`）
  - `apps/muse/hub/index.html` 中部分内联线性 SVG 图标路径（如 `#icon-settings`、`#icon-sun`、`#icon-copy`）参考或源自 Feather Icons（©2013-2023 Cole Bemis，MIT），完整声明位于 [`apps/muse/hub/THIRD_PARTY_NOTICES.md`](../apps/muse/hub/THIRD_PARTY_NOTICES.md) 并随 Hub 资源分发。
- **pmndrs/postprocessing**（`zlib`）
  - `widgets/now-playing/spectrum-gpu.js` 的多尺度辉光降采样 / 上采样 GLSL 滤波核修改自 `pmndrs/postprocessing`（©2015 Raoul van Rüschen，zlib）。固定 revision、改动说明与完整原文保存在 [`widgets/now-playing/THIRD_PARTY_NOTICES.md`](../widgets/now-playing/THIRD_PARTY_NOTICES.md) 并随挂件包与应用资源分发。
- **ZCOOL XiaoWei 站酷小薇体**（`SIL OFL-1.1`）
  - `wallpapers/rain-glass/press-type.css` 内嵌了子集化（4001 字形）的 WOFF2 离线字体，完整版权与 SIL Open Font License 1.1 原文保留于 [`wallpapers/rain-glass/OFL-ZCOOL-XiaoWei.txt`](../wallpapers/rain-glass/OFL-ZCOOL-XiaoWei.txt)。分发 `wallpapers/rain-glass` 时须保留该许可文件。
- **[Fraunces](https://github.com/undercasetype/Fraunces) / Fraunces Press**（`SIL OFL-1.1`）
  - Copyright 2020 The Fraunces Project Authors。`wallpapers/rain-glass/fonts/` 中的 Fraunces Press 正体和斜体由 FontTools 从 `@fontsource-variable/fraunces` 5.3.2 的 Latin 可变字体生成。分发时须保留[版权与许可原文](../wallpapers/rain-glass/fonts/OFL-Fraunces.txt)。
- **Bebas Neue**（`SIL OFL-1.1`）
  - `wallpapers/itachi-night/assets/fonts/bebas-neue-regular.woff2`（13.8 KB）为开源字体 Bebas Neue（©2010-2019 Dharma Type，SIL OFL-1.1）的时钟数字子集。
- **壁纸媒体素材说明**
  - `wallpapers/spectrum-bars/` 为纯程序化绘制参考包，无外部音视频素材。
  - `wallpapers/rain-glass/`、`wallpapers/aurora-night/`、`wallpapers/summer-breeze/` 与 `wallpapers/itachi-night/` 中的生成式视频/图像素材并非纯代码产物，公开二次分发前请同时核对各壁纸包 `README.md` 中的素材来源与使用条款。所有大型视频循环文件（`.webm`）与独立壁纸压缩包均统一通过 GitHub Releases 分发，不进入 Git 代码仓库。
- **测试音频素材**
  - [`tests/fixtures/tone.ogg`](../tests/fixtures/README.md) 为自行合成的 440 Hz 正弦音，按 **CC0-1.0** 释放。
- **muse Web 默认演示曲目**
  - 雨夜唱片店默认曲：*Roof Tops* by **HoliznaCC0**（<https://freemusicarchive.org/music/holiznacc0/summer-air-lo-fi/roof-tops/>），采用 **CC0 1.0**，经 GitHub Releases（`track-rain-glass.mp3`）分发。
  - 壁纸示例默认曲：*Pattern Recognition* by **Punch Deck**（<https://punchdeck.bandcamp.com/track/pattern-recognition>），采用 **CC BY 4.0**（<https://creativecommons.org/licenses/by/4.0/>，经 `-14 LUFS` 响度归一与 192 kbps MP3 转码），经 GitHub Releases（`track-spectrum-bars.mp3`）分发。
  - 盛夏晴风（*花·云·风*）、极光夜咏（*Outrun the Night*）与 itachi（*また今度*）默认曲为项目原创配乐（by **italink**），经 GitHub Releases（`track-summer-breeze.mp3`、`track-aurora-night.mp3`、`track-itachi-night.mp3`）分发。

## 5. 算法文献与开源思路致谢（未拷贝上游源码）

- **变窗频谱带宽规则**：`engine/muse/Analysis.cpp` 的带宽决定窗长思想参考了 Brown (1991) Constant-Q 理论及 TF3RDL → [`stuerp/foo_vis_spectrum_analyzer`](https://github.com/stuerp/foo_vis_spectrum_analyzer)（MIT）的变窗思路，引擎采用独立的因果末端取窗与 AVX2 实现。
- **实时节奏跟踪**：`engine/muse/private/RhythmTracker.cpp` 为独立实现的轻量流式节奏算法，算法原理参考 Daniel P. W. Ellis (2007) 等公开论文，不拷贝外部库源码。

## 6. 在线歌词查询接口免责说明

`apps/muse/platform/windows/NowPlaying.cpp` 与 `examples/algorithmconsole/nowplaying/LyricsClient.cpp` 在运行时按需通过公开 HTTPS 接口查询 LRCLIB、QQ 音乐与网易云音乐以获取逐行同步歌词。歌词内容版权归原权利人所有，本项目仅做实时展示而不缓存或再分发歌词库；使用者与再分发者应自行遵守对应第三方服务的条款与适用法律。

---

**发行包内许可证位置**：
- `muse` Windows 预览 ZIP：根目录 `LICENSE`、第三方许可位于 `licenses/`（Qt 许可与 SBOM 位于 `licenses/Qt/`，FFmpeg 许可与构建说明位于 `licenses/FFmpeg/`），对应源码归档为 `muse-source.zip`；Stems 模型与 Runtime 许可位于 `stems/`。
- SDK / Algorithm Console 发行包（`cmake --install` / `tools/package.ps1`）：`share/licenses/muse/`。
