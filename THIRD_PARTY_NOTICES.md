# Third-Party Notices

本项目（muse）自身源码按 **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** 开源，完整协议原文见仓库根目录 [`LICENSE`](LICENSE)。

本项目依赖或包含多项第三方开源组件、字体、图标与运行时库。完整的上游版本、SHA256、许可证文本路径、打包分发义务及算法参考说明统一维护在：

- [docs/THIRD_PARTY_NOTICES.md](docs/THIRD_PARTY_NOTICES.md)

## 主要第三方组件速览

| 组件 | 许可证 | 仓库内许可文件 / 说明 |
| --- | --- | --- |
| FFTW 3.3.9 | GPL-2.0-or-later | [`3rdparty/fftw3/COPYING`](3rdparty/fftw3/COPYING)、[`COPYRIGHT`](3rdparty/fftw3/COPYRIGHT)、[`AUTHORS`](3rdparty/fftw3/AUTHORS) |
| stb_vorbis v1.22 | MIT / Public Domain | [`3rdparty/stb_vorbis/LICENSE`](3rdparty/stb_vorbis/LICENSE) |
| nlohmann/json 3.12.0 | MIT | [`3rdparty/nlohmann-json/LICENSE.MIT`](3rdparty/nlohmann-json/LICENSE.MIT) |
| Qt Framework 6.12.1 & Qt WebEngine 6.140.0 (Chromium) | LGPL-3.0 / GPL-3.0 / LGPL-2.1 / BSD 等 | [`3rdparty/qt-release/LICENSES/`](3rdparty/qt-release/LICENSES/)、[`WebEngine-Attributions/`](3rdparty/qt-release/WebEngine-Attributions/index.html) |
| Zstandard 1.5.7（仅源码自建 Qt 需要时） | BSD-3-Clause | [`3rdparty/zstd-runtime/LICENSE`](3rdparty/zstd-runtime/LICENSE) |
| ONNX Runtime DirectML 1.24.4（可选 Stems） | MIT | 随 Stems Runtime 包 `runtime/licenses/` 分发 |
| Microsoft DirectML 1.15.4（可选 Stems） | Microsoft Proprietary | 随 Stems Runtime 包 `runtime/licenses/` 分发 |
| SCNet / demixr-export / sevagh-demucs-onnx（可选 Stems） | MIT | [`engine/musestems/native/licenses/`](engine/musestems/native/licenses/) |
| pmndrs/postprocessing（挂件辉光滤波核） | zlib | [`widgets/now-playing/THIRD_PARTY_NOTICES.md`](widgets/now-playing/THIRD_PARTY_NOTICES.md) |
| Feather Icons（Hub 部分 SVG 图标） | MIT | [`apps/muse/hub/THIRD_PARTY_NOTICES.md`](apps/muse/hub/THIRD_PARTY_NOTICES.md) |
| ZCOOL XiaoWei 站酷小薇体（`wallpapers/rain-glass`） | SIL OFL-1.1 | [`wallpapers/rain-glass/OFL-ZCOOL-XiaoWei.txt`](wallpapers/rain-glass/OFL-ZCOOL-XiaoWei.txt) |
| Fraunces Press（`wallpapers/rain-glass`） | SIL OFL-1.1 | [`wallpapers/rain-glass/fonts/OFL-Fraunces.txt`](wallpapers/rain-glass/fonts/OFL-Fraunces.txt) |
| Bebas Neue（`wallpapers/itachi-night` 精简时钟数字子集） | SIL OFL-1.1 | 见 [`docs/THIRD_PARTY_NOTICES.md`](docs/THIRD_PARTY_NOTICES.md) |
| Microsoft Visual C++ Runtime / DirectX Shader Compiler | Microsoft / UIUC-NCSA | 见 [`docs/THIRD_PARTY_NOTICES.md`](docs/THIRD_PARTY_NOTICES.md) |
| FFmpeg 9.1（`GyanD/codexffmpeg essentials_build`，随 Windows 应用发布携带） | GPL-3.0 | 随发行包 `licenses/FFmpeg/` 分发，详见 [`docs/THIRD_PARTY_NOTICES.md`](docs/THIRD_PARTY_NOTICES.md) |
| Emscripten Runtime / LLVM `libc++` / `musl`（`apps/muse-web/wasm/muse-dsp.wasm`） | MIT / NCSA / Apache-2.0 WITH LLVM-exception | 随 WebAssembly 产物静态链接，详见 [`docs/THIRD_PARTY_NOTICES.md`](docs/THIRD_PARTY_NOTICES.md) |
| LiQWYD — *The Ocean*（`muse Web` 盛夏晴风默认曲，经 Release 分发） | CC BY 4.0 | Source: <https://liqwyd.bandcamp.com/track/the-ocean> · License: <https://creativecommons.org/licenses/by/4.0/> · Changes: loudnorm (-14 LUFS) & 192 kbps MP3 transcode，独立受 CC BY 4.0 约束，不纳入 GPL-3.0 |
| Punch Deck — *Blue Hour*（`muse Web` 极光夜咏默认曲，经 Release 分发） | CC BY 4.0 | Source: <https://punchdeck.bandcamp.com/track/blue-hour> · License: <https://creativecommons.org/licenses/by/4.0/> · Changes: loudnorm (-14 LUFS) & 192 kbps MP3 transcode，独立受 CC BY 4.0 约束，不纳入 GPL-3.0 |
| Scott Buckley — *What We Don't Say*（`muse Web` itachi 默认曲，经 Release 分发） | CC BY 4.0 | Source: <https://www.scottbuckley.com.au/library/what-we-dont-say/> / <https://scottbuckley.bandcamp.com/track/what-we-dont-say> · License: <https://creativecommons.org/licenses/by/4.0/> · Changes: loudnorm (-14 LUFS) & 192 kbps MP3 transcode，独立受 CC BY 4.0 约束，不纳入 GPL-3.0 |
| HoliznaCC0 — *Roof Tops*（`muse Web` 雨夜唱片店默认曲，经 Release 分发） | CC0 1.0 | Source: <https://freemusicarchive.org/music/holiznacc0/summer-air-lo-fi/roof-tops/> · License: <https://creativecommons.org/publicdomain/zero/1.0/> · Changes: loudnorm (-14 LUFS) & 192 kbps MP3 transcode，不纳入 GPL-3.0 |
| Punch Deck — *Pattern Recognition*（`muse Web` 壁纸示例默认曲，经 Release 分发） | CC BY 4.0 | Source: <https://punchdeck.bandcamp.com/track/pattern-recognition> · License: <https://creativecommons.org/licenses/by/4.0/> · Changes: loudnorm (-14 LUFS) & 192 kbps MP3 transcode，独立受 CC BY 4.0 约束，不纳入 GPL-3.0 |
