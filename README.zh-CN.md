<p align="center">
  <img src="apps/muse/assets/muse-icon-source.png" alt="muse 图标" width="88" />
</p>

<h1 align="center">muse</h1>

<p align="center">
  <strong>让声音成为桌面的风景。</strong>
</p>

<p align="center">
  面向 Windows 的实时音频可视化桌面壁纸与透明挂件工作台——基于原生 C++17 音频分析引擎、开放 HTML / WebGL2 内容包、可选实时四轨声部分离、确定性离线 MP4 渲染，以及内置本机 MCP Server 的 AI Agent 共创能力。
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D4?style=flat-square" alt="Platform: Windows 10/11 x64" />
  <img src="https://img.shields.io/badge/Stack-C%2B%2B17%20%C2%B7%20Qt%206.12%20%C2%B7%20WebGL2-41CD52?style=flat-square" alt="Stack: C++17, Qt 6.12, WebGL2" />
  <img src="https://img.shields.io/badge/AI%20Native-In--Process%20MCP-0EA5E9?style=flat-square" alt="AI Native: In-Process MCP" />
  <a href="https://italink.github.io/muse/"><img src="https://img.shields.io/badge/%E5%9C%A8%E7%BA%BF%E4%BD%93%E9%AA%8C-muse%20Web%20(WASM)-14B8A6?style=flat-square" alt="在线体验: muse Web (WASM)" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0--or--later-blue?style=flat-square" alt="License: GPL-3.0-or-later" /></a>
</p>

<p align="center">
  <a href="README.md">English</a> · <strong>简体中文</strong>
</p>

<p align="center">
  <a href="#核心特性">核心特性</a> ·
  <a href="#壁纸与挂件画廊">画廊</a> ·
  <a href="#壁纸中心hub">壁纸中心</a> ·
  <a href="#与-ai-agent-共创内置-mcp--skills">AI 共创与 MCP</a> ·
  <a href="#快速开始">快速开始</a> ·
  <a href="#开发者c17-sdk-与算法控制台">C++17 SDK</a>
</p>

<p align="center">
  <img src="docs/assets/hero.jpg" alt="muse 极光夜咏实时音频可视化壁纸" width="100%" />
</p>

---

## 核心特性

- **实时音频分析与独立节奏引擎** — 支持 Windows 系统输出（WASAPI Loopback）、麦克风输入以及输出 + 输入混合采集。默认 256 柱变窗频谱（`40–12,000 Hz`，运行时 AVX2 加速）与独立音头、重音、拍内相位及 BPM 跟踪并行运行，调整视觉参数不会重置节奏状态；支持全屏自动暂停与开机自启。
- **动态壁纸与透明桌面挂件** — 将 4K 循环视频、Canvas 或 WebGL2 动态壁纸与最多 4 个独立悬浮透明挂件自由组合。挂件支持拖拽、缩放、置顶、横向/环形布局、频带镜像与多尺度 WebGL2 辉光，重启后自动恢复位置与参数。
- **实时媒体信息与逐行同步歌词** — 通过 Windows Media Session（GSMTC）读取播放器曲名、歌手、专辑封面与播放进度，按需匹配逐行同步歌词并与壁纸画面自然融合。
- **可选进程内实时四轨分离（Stems）** — 纯 C++ / ONNX Runtime / DirectML 运行 SCNet（无需 Python 运行时），将实时音乐拆分为 **Vocals / Drums / Bass / Other / Accompaniment** 分别驱动视觉，提供低延迟（~0.5 s）、平衡（~1 s）、质量（~2 s）三档预设。
- **确定性离线渲染出片（Offline Rendering）** — 告别墙钟录屏，结合整曲非因果分析、宿主统一 `Frame Clock`、显式曲目/歌词信息与透明挂件合成，调用本地 `ffmpeg` 并支持多 Worker 分段并行导出音画同步 MP4。
- **零门槛开放 Web 内容协议** — 壁纸与挂件使用标准 HTML、CSS、JavaScript 与 WebGL2 编写。在 `wallpaper.json` / `widget.json` 中声明参数即可自动生成 Hub 控制面板，双击 HTML 即可在浏览器本地预览，目录打包即可直接分享。

---

## 壁纸与挂件画廊

### 壁纸包

<table>
  <tr>
    <td align="center" width="50%">
      <a href="wallpapers/aurora-night/README.md"><img src="wallpapers/aurora-night/thumbnail.png" alt="极光夜咏" /></a><br />
      <strong>极光夜咏 · Aurora Nocturne</strong><br />
      <sub>4K 无缝循环动景 · 极光柱/流带/星座连线频谱 · 星芒粒子消散歌词</sub>
    </td>
    <td align="center" width="50%">
      <a href="wallpapers/summer-breeze/README.md"><img src="wallpapers/summer-breeze/thumbnail.webp" alt="盛夏晴风" /></a><br />
      <strong>盛夏晴风 · Summer Breeze</strong><br />
      <sub>4K 晴空循环动景 · WebGL2 体积薄纱流光与日晕 · 逆光溶散歌词</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <a href="wallpapers/rain-glass/README.md"><img src="wallpapers/rain-glass/thumbnail.png" alt="雨夜唱片店" /></a><br />
      <strong>雨夜唱片店 · Rainy Record Shop</strong><br />
      <sub>雨滴玻璃折射 · 城市远近灯火散景 · 玻璃后与表面融合频谱</sub>
    </td>
    <td align="center" width="50%">
      <a href="wallpapers/spectrum-bars/README.md"><img src="wallpapers/spectrum-bars/thumbnail.png" alt="壁纸示例" /></a><br />
      <strong>壁纸示例 · Spectrum Bars</strong><br />
      <sub>轻量极简 Wallpaper Package v1 参考模板，开箱即改</sub>
    </td>
  </tr>
</table>

> **在线体验**：无需安装即可直接在浏览器打开 [**muse Web**](https://italink.github.io/muse/)（与桌面端共享同一份 C++ 源码编译的 WebAssembly SIMD128 音频引擎）。  
> **视频壁纸素材下载**：为保持 Git 仓库轻量，所有大型 `.webm` 循环视频（`aurora-night`、`summer-breeze`、`itachi-night`）及独立壁纸压缩包均统一通过 [GitHub Releases](https://github.com/Italink/muse/releases) 分发；克隆源码后可运行 `.\tools\fetch-wallpapers.ps1` 一键拉取到本地目录。

### 透明桌面挂件

<table>
  <tr>
    <td width="42%">
      <a href="widgets/now-playing/README.md"><img src="widgets/now-playing/thumbnail.png" alt="透明频谱挂件" /></a>
    </td>
    <td width="58%">
      <strong>透明频谱挂件</strong>（<code>widgets/now-playing</code>）<br /><br />
      纯透明悬浮 WebGL2 频谱挂件，内置 39 项由 Manifest 自动生成的参数：支持横向与环形扇段布局、频带镜像、柱/线/面积/点四种形态及多尺度 GPU 辉光；两种布局分别记忆尺寸，音频自动跟随当前音源。
    </td>
  </tr>
</table>

---

## 壁纸中心（Hub）

在一个紧凑的 Qt 窗口中集中管理壁纸库、实时调节 Manifest 参数、启停最多 4 个桌面挂件、切换音频采集源，并支持浅色 / 深色主题即时切换（`Alt+T`）与系统托盘低占用常驻。

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/assets/hub-light.png" alt="muse Hub 浅色主题" /><br />
      <sub>浅色主题</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/assets/hub-dark.png" alt="muse Hub 深色主题" /><br />
      <sub>深色主题</sub>
    </td>
  </tr>
</table>

---

## 与 AI Agent 共创（内置 MCP & Skills）

`muse` 原生面向 AI Agent 协作设计——创作新壁纸、定制桌面挂件或编排离线视频出片，全程无需源码或 C++ 构建环境。

| 阶段 | 内置 Skills | 工作流 |
| --- | --- | --- |
| **1. 设计讨论** | [`muse-design`](.agents/skills/muse-design/SKILL.md) | 用自然语言描述氛围、构图与音乐联动方式，Agent 分轮与你收敛视觉方案与参数布局。 |
| **2. 素材与实现** | [`muse-wallpaper-loop`](.agents/skills/muse-wallpaper-loop/SKILL.md) · [`muse-wallpaper`](.agents/skills/muse-wallpaper/SKILL.md) · [`muse-widget`](.agents/skills/muse-widget/SKILL.md) | 生产无缝循环动景素材，或直接编写可独立分享的 HTML/CSS/JS/WebGL2 壁纸包与挂件包。 |
| **3. 实机操控与出片** | [`muse-control`](.agents/skills/muse-control/SKILL.md) · [`muse-render`](.agents/skills/muse-render/SKILL.md) | 通过运行中 `muse.exe` 内置的 **Streamable HTTP MCP Server**，直接校验安装包、切换壁纸、实时调参、读取真实渲染截图与页面报错，或编排离线渲染导出 MP4。 |

> **本机安全边界**：内置 MCP Server 仅监听回环地址 `127.0.0.1`，所有请求均需携带随机 Bearer token，连接信息保存在仅当前用户可读的 `%LOCALAPPDATA%/muse/mcp.json`。协议详情见 [docs/muse-mcp.md](docs/muse-mcp.md)。

---

## 快速开始

### 方式一：下载 Windows 绿色预览包（Releases）

发版后将在 **[GitHub Releases](https://github.com/Italink/muse/releases)** 提供 Windows 10/11 x64 免安装 ZIP（已内置 Qt 6.12.1、Qt WebEngine 与 MSVC Runtime，无需额外安装 WebView2）：

1. 解压到任意普通目录（保留 `muse.exe` 旁的 `hub/`、`wallpapers/`、`widgets/` 及 Qt 运行库目录）。
2. 双击 `muse.exe`，播放音乐即可看到桌面实时响应。
3. 日常使用、手动导入壁纸/挂件包与接入 AI Agent 说明见 [docs/muse-preview-readme.md](docs/muse-preview-readme.md)。

### 方式二：从源码构建（Windows 10/11 x64）

环境要求：**MSVC 2022+（Visual Studio Developer PowerShell x64）**、**CMake 3.25+**、**Ninja**、**Qt 6.12.1 MSVC x64**（Widgets、Network、WebChannel、Positioning、Declarative）以及匹配的 **Qt WebEngine 6.140.0 Extension**。

```powershell
# 构建 muse 桌面应用并运行自动化测试
.\tools\build-muse.ps1 -QtRoot <Qt 6.12.1 安装目录> -EnableTests
ctest --test-dir build/muse-qt --output-on-failure

# 启动 muse
& .\build\muse-qt\apps\muse\Release\muse.exe
```

也可提前设置环境变量 `MUSE_QT_ROOT`（或 `QTDIR`）后省略 `-QtRoot`。可选四轨分轨构建（`-StemBundle`）、预览烟测与 ZIP 打包（`tools/package-muse.ps1`）详见 [apps/muse/README.md](apps/muse/README.md)。

---

## 开发者：C++17 SDK 与算法控制台

除桌面应用外，仓库还提供可独立集成的 C++17 音频分析库 `muse::muse` 与可选分轨模块 `muse::Stems`，公共头文件不依赖 Qt 或 Windows 头文件。

```cpp
#include <spectrum/Session.h>

spectrum::AudioSession session;
auto reader = session.reader();

if (auto started = session.start(spectrum::Source::systemOutput()); !started) {
    showError(started.error().message);
}

spectrum::ConfigPatch patch;
patch.spectrum.peakWidth = 2;
session.configure(patch);

const auto& state = reader.read();
```

### 仅构建与安装核心 C++ SDK（无需 Qt）

```powershell
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DSPECTRUM_BUILD_DEMOS=OFF -DBUILD_TESTING=OFF
cmake --build build/core --parallel 8
cmake --install build/core --prefix build/sdk
```

安装后在外部项目中使用 `find_package(muse CONFIG REQUIRED)` 并链接 `muse::muse`（开启 `-DSPECTRUM_BUILD_STEMS=ON` 时提供 `muse::Stems`）。

### Algorithm Console（DSP 与四轨调试控制台）

仓库内置 Qt Widgets 调试台（`examples/algorithmconsole/`），用于可视化检验频谱参数、独立节奏面板、麦克风/混合采集、GSMTC 歌词及四轨性能挡位：

```powershell
# 在已加载 MSVC 开发环境并设置 QTDIR 的终端中运行
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
& .\tools\deploy-qt.ps1
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe
```

### 工程目录与文档导航

| 目录 / 文件 | 说明 |
| --- | --- |
| [`apps/muse/`](apps/muse/README.md) | Qt 6.12 Windows 桌面宿主、Hub 界面、Windows 桌面挂载与 GSMTC 适配、本机 MCP Server、离线渲染器 |
| [`apps/muse-web/`](apps/muse-web/README.md) | 纯浏览器 **muse Web** 宿主（同一份 C++ 源码编译为 WASM SIMD128，部署至 GitHub Pages，支持本地音乐/歌词与 WebCodecs MP4 导出） |
| [`wallpapers/`](wallpapers/README.md) · [`widgets/`](widgets/README.md) | 开放壁纸包与挂件包规范及内置参考作品 |
| [`.agents/skills/`](.agents/skills/muse-design/SKILL.md) | 内置 AI Agent 技能集（设计访谈、循环素材、壁纸/挂件实现、MCP 控制、离线渲染） |
| [`include/spectrum/`](include/spectrum/) · [`engine/muse/`](engine/muse/) | C++17 核心音频采集、解码、频谱与节奏分析 SDK（`muse::muse`） |
| [`engine/musestems/`](engine/musestems/native/README.md) | 可选原生 C++ / ONNX Runtime / DirectML 四轨分离模块（`muse::Stems`） |
| [`examples/algorithmconsole/`](examples/algorithmconsole/stems/README.md) | Qt Widgets 算法与分轨调试台 |
| [`docs/design/`](docs/design/realtime-core.md) · [`docs/adr/`](docs/adr/) | 核心模块设计文档（`realtime-core`、`realtime-session`、`rhythm-frame`、`stems-api`、`now-playing`、`microphone-capture`）与架构决策记录（ADR） |
| [`CONTEXT.md`](CONTEXT.md) | 全仓库统一的领域术语表（Canonical Terms） |

---

## 开源许可与社区

- **主许可证**：本项目源码采用 **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)**，详见 [LICENSE](LICENSE)。
- **第三方许可与声明**：全部第三方库、字体、图标与运行时声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 [docs/THIRD_PARTY_NOTICES.md](docs/THIRD_PARTY_NOTICES.md)。
- **参与贡献**：构建环境、代码风格（`.clang-format`）与提 PR 规范见 [CONTRIBUTING.md](CONTRIBUTING.md)。
- **安全策略**：安全边界与漏洞报告渠道见 [SECURITY.md](SECURITY.md)。
