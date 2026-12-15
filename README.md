<p align="center">
  <img src="apps/muse/assets/muse-icon-source.png" alt="muse logo" width="88" />
</p>

<h1 align="center">muse</h1>

<p align="center">
  <strong>Turn sound into living desktop scenery.</strong>
</p>

<p align="center">
  A Windows audio-reactive desktop wallpaper &amp; transparent widget studio powered by a native C++17 DSP engine, open HTML/WebGL2 packages, optional real-time 4-stem separation, deterministic offline MP4 rendering, and an in-process MCP server for AI agents.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D4?style=flat-square" alt="Platform: Windows 10/11 x64" />
  <img src="https://img.shields.io/badge/Stack-C%2B%2B17%20%C2%B7%20Qt%206.12%20%C2%B7%20WebGL2-41CD52?style=flat-square" alt="Stack: C++17, Qt 6.12, WebGL2" />
  <img src="https://img.shields.io/badge/AI%20Native-In--Process%20MCP-0EA5E9?style=flat-square" alt="AI Native: In-Process MCP" />
  <a href="https://italink.github.io/muse/"><img src="https://img.shields.io/badge/Live%20Demo-muse%20Web%20(WASM)-14B8A6?style=flat-square" alt="Live Demo: muse Web (WASM)" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0--or--later-blue?style=flat-square" alt="License: GPL-3.0-or-later" /></a>
</p>

<p align="center">
  <strong>English</strong> · <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#gallery">Gallery</a> ·
  <a href="#hub-interface">Hub</a> ·
  <a href="#create-with-ai-agents">AI Agents &amp; MCP</a> ·
  <a href="#quick-start">Quick Start</a> ·
  <a href="#for-developers-c17-sdk--algorithm-console">C++17 SDK</a>
</p>

<p align="center">
  <img src="docs/assets/hero.jpg" alt="muse Aurora Nocturne live audio-reactive wallpaper" width="100%" />
</p>

---

## Features

- **Real-time Audio & Independent Rhythm Engine** — Captures Windows system output (WASAPI Loopback), microphone input, or mixed output + input. Drives a 256-band variable-window spectrum (`40–12,000 Hz`, AVX2 runtime dispatch) alongside independent onset, accent, beat phase, and BPM tracking that never resets when visual parameters change. Automatically pauses when fullscreen apps run and optionally launches at Windows login.
- **Living Wallpapers & Transparent Desktop Widgets** — Pair video, Canvas, or WebGL2 wallpapers with up to four independent floating widgets. Drag, resize, pin always-on-top, and customize horizontal or radial layouts, frequency mirroring, and multi-scale GPU bloom—positions and settings persist across restarts.
- **Live Media Info & Synced Lyrics** — Reads Windows Media Sessions (GSMTC) for the current track title, artist, album artwork, and playback timeline, paired with on-demand line-synced lyrics.
- **Optional Real-time 4-Stem Separation (`Stems`)** — Runs SCNet in-process via native C++ / ONNX Runtime / DirectML (no Python runtime required) to separate live music into **Vocals**, **Drums**, **Bass**, **Other**, and **Accompaniment**, with three unified presets (`LowLatency ~0.5 s`, `Balanced ~1 s`, `Quality ~2 s`).
- **Deterministic Offline Rendering** — Export frame-accurate, audio-synced MP4 videos without real-time screen recording. Combines full-track non-causal analysis, a host-driven `Frame Clock`, explicit track/lyrics metadata, transparent widget compositing, and multi-worker parallel rendering via local `ffmpeg`.
- **Open Web Package Format** — Build wallpapers and widgets with standard HTML, CSS, JavaScript, and WebGL2. Declare parameters in `wallpaper.json` or `widget.json` to auto-generate Hub controls, preview directly in any browser, and share as self-contained folders.

---

## Gallery

### Wallpapers

<table>
  <tr>
    <td align="center" width="50%">
      <a href="wallpapers/aurora-night/README.md"><img src="wallpapers/aurora-night/thumbnail.png" alt="Aurora Nocturne" /></a><br />
      <strong>Aurora Nocturne</strong><br />
      <sub>4K seamless loop · aurora bars, ribbon &amp; constellation spectrum · dissolving star-dust lyrics</sub>
    </td>
    <td align="center" width="50%">
      <a href="wallpapers/summer-breeze/README.md"><img src="wallpapers/summer-breeze/thumbnail.webp" alt="Summer Breeze" /></a><br />
      <strong>Summer Breeze</strong><br />
      <sub>4K sunlit sky loop · WebGL2 volumetric veil ribbons &amp; solar halo · backlit lyric dissolve</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <a href="wallpapers/rain-glass/README.md"><img src="wallpapers/rain-glass/thumbnail.png" alt="Rainy Record Shop" /></a><br />
      <strong>Rainy Record Shop</strong><br />
      <sub>Rain-on-glass refraction · layered city bokeh · behind-glass &amp; surface audio spectrum</sub>
    </td>
    <td align="center" width="50%">
      <a href="wallpapers/spectrum-bars/README.md"><img src="wallpapers/spectrum-bars/thumbnail.png" alt="Spectrum Bars" /></a><br />
      <strong>Spectrum Bars</strong><br />
      <sub>Clean reference Wallpaper Package v1 · ready to fork and customize</sub>
    </td>
  </tr>
</table>

> **Try online**: Launch [**muse Web**](https://italink.github.io/muse/) directly in Chrome/Edge (powered by the exact same C++ core compiled to WebAssembly SIMD128).  
> **Video Wallpaper Assets**: To keep the Git repository lightweight, all large `.webm` video loops (`aurora-night`, `summer-breeze`, `itachi-night`) and standalone wallpaper ZIP packages are distributed via [GitHub Releases](https://github.com/Italink/muse/releases) (run `.\tools\fetch-wallpapers.ps1` after cloning to fetch them locally).

### Transparent Desktop Widget

<table>
  <tr>
    <td width="42%">
      <a href="widgets/now-playing/README.md"><img src="widgets/now-playing/thumbnail.png" alt="Transparent Spectrum Widget" /></a>
    </td>
    <td width="58%">
      <strong>Transparent Spectrum Widget</strong> (<code>widgets/now-playing</code>)<br /><br />
      Floating, click-through-ready WebGL2 spectrum widget with 39 manifest-driven controls: horizontal and radial fan layouts, frequency-band mirroring, bar / line / area / dot renderers, and multi-scale GPU bloom. Remembers independent sizes per layout and follows the active audio source automatically.
    </td>
  </tr>
</table>

---

## Hub Interface

Manage installed wallpapers, tweak live manifest parameters, toggle up to four desktop widgets, switch audio capture sources, and flip between Light and Dark themes (`Alt+T`) from a single compact Qt window that stays quietly in the system tray.

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/assets/hub-light.png" alt="muse Hub Light Theme" /><br />
      <sub>Light Theme</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/assets/hub-dark.png" alt="muse Hub Dark Theme" /><br />
      <sub>Dark Theme</sub>
    </td>
  </tr>
</table>

---

## Create with AI Agents

`muse` is designed to collaborate directly with coding and creative AI agents—no C++ build environment required for creating wallpapers, widgets, or rendered videos.

| Step | Bundled Skills | What Happens |
| --- | --- | --- |
| **1. Design** | [`muse-design`](.agents/skills/muse-design/SKILL.md) | Describe the mood, layout, and music reaction you want. The agent interviews you to lock down composition, palette, and parameter structure before writing code. |
| **2. Create** | [`muse-wallpaper-loop`](.agents/skills/muse-wallpaper-loop/SKILL.md) · [`muse-wallpaper`](.agents/skills/muse-wallpaper/SKILL.md) · [`muse-widget`](.agents/skills/muse-widget/SKILL.md) | Produce seamless video loops or implement self-contained HTML/CSS/JS/WebGL2 Wallpaper and Widget Packages with manifest-driven Hub controls. |
| **3. Control & Render** | [`muse-control`](.agents/skills/muse-control/SKILL.md) · [`muse-render`](.agents/skills/muse-render/SKILL.md) | Connect directly to the running `muse.exe` via its **in-process Streamable HTTP MCP server** to validate and install packages, apply wallpapers, live-tune parameters, capture real rendered frames, inspect JS errors, and export offline MP4 videos. |

> **Local-only Security Boundary**: The built-in MCP server binds exclusively to `127.0.0.1` and authenticates every request with a random Bearer token stored in an owner-only `%LOCALAPPDATA%/muse/mcp.json` file. Full protocol details live in [docs/muse-mcp.md](docs/muse-mcp.md).

---

## Quick Start

### Option 1: Portable Windows Build (Releases)

Prebuilt Windows 10/11 x64 portable ZIP archives (bundling Qt 6.12.1, Qt WebEngine, and MSVC Runtime—no WebView2 needed) will be published on **[GitHub Releases](https://github.com/Italink/muse/releases)** once tagged.

1. Download and extract the ZIP archive into any folder (keep `muse.exe` together with `hub/`, `wallpapers/`, `widgets/`, and Qt runtime folders).
2. Double-click `muse.exe` and play music—your desktop reacts immediately.
3. See [docs/muse-preview-readme.md](docs/muse-preview-readme.md) for everyday usage, adding custom packages, and connecting an AI agent.

### Option 2: Build from Source (Windows 10/11 x64)

Prerequisites: **MSVC 2022+ (Visual Studio Developer PowerShell x64)**, **CMake 3.25+**, **Ninja**, **Qt 6.12.1 MSVC x64** (Widgets, Network, WebChannel, Positioning, Declarative), and the matching **Qt WebEngine 6.140.0 Extension**.

```powershell
# Build muse desktop app and run automated tests
.\tools\build-muse.ps1 -QtRoot <path-to-Qt-6.12.1-msvc2022_64> -EnableTests
ctest --test-dir build/muse-qt --output-on-failure

# Launch muse
& .\build\muse-qt\apps\muse\Release\muse.exe
```

You can also set `MUSE_QT_ROOT` (or `QTDIR`) and omit `-QtRoot`. For optional 4-stem separation builds (`-StemBundle`), preview smoke tests, and ZIP packaging (`tools/package-muse.ps1`), see [apps/muse/README.md](apps/muse/README.md).

---

## For Developers: C++17 SDK & Algorithm Console

Under the hood, `muse` ships a standalone C++17 audio analysis engine (`muse::muse`) and optional stem separation module (`muse::Stems`) with **zero Qt or Windows header dependencies** in the public API.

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

### Build & Install Core C++ SDK (No Qt Required)

```powershell
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DSPECTRUM_BUILD_DEMOS=OFF -DBUILD_TESTING=OFF
cmake --build build/core --parallel 8
cmake --install build/core --prefix build/sdk
```

Consume via CMake with `find_package(muse CONFIG REQUIRED)` and link `muse::muse` (or `muse::Stems` when built with `-DSPECTRUM_BUILD_STEMS=ON`).

### Algorithm Console (DSP & Stems Workbench)

The repository also includes a Qt Widgets Algorithm Console (`examples/algorithmconsole/`) for inspecting live spectra, rhythm trackers, microphone/mixed capture, GSMTC lyrics, and 4-stem separation presets:

```powershell
# In Visual Studio Developer PowerShell x64 with QTDIR set
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
& .\tools\deploy-qt.ps1
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe
```

### Repository Map & Documentation

| Path | Description |
| --- | --- |
| [`apps/muse/`](apps/muse/README.md) | Qt 6.12 Windows desktop host, Hub UI, Windows desktop & GSMTC adapters, MCP server, offline renderer |
| [`apps/muse-web/`](apps/muse-web/README.md) | Pure-browser **muse Web** host for GitHub Pages (single-source C++ Emscripten WASM SIMD128 DSP, local music & LRC, WebCodecs MP4 export) |
| [`wallpapers/`](wallpapers/README.md) · [`widgets/`](widgets/README.md) | Open Wallpaper & Widget Package specifications and reference packages |
| [`.agents/skills/`](.agents/skills/muse-design/SKILL.md) | Bundled agent skills for design, loop creation, implementation, MCP control, and offline rendering |
| [`include/spectrum/`](include/spectrum/) · [`engine/muse/`](engine/muse/) | Core C++17 audio capture, playback, spectrum, and rhythm analysis SDK (`muse::muse`) |
| [`engine/musestems/`](engine/musestems/native/README.md) | Optional native C++ / ONNX Runtime / DirectML 4-stem separation module (`muse::Stems`) |
| [`examples/algorithmconsole/`](examples/algorithmconsole/stems/README.md) | Qt Widgets DSP & 4-stem workbench |
| [`docs/design/`](docs/design/realtime-core.md) · [`docs/adr/`](docs/adr/) | API design docs (`realtime-core`, `realtime-session`, `rhythm-frame`, `stems-api`, `now-playing`, `microphone-capture`) and Architecture Decision Records |
| [`CONTEXT.md`](CONTEXT.md) | Canonical domain terminology shared across code, docs, and skills |

---

## License & Community

- **License**: Distributed under the **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** — see [LICENSE](LICENSE).
- **Third-Party Notices**: Full license texts, attribution records, and packaging compliance details are documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [docs/THIRD_PARTY_NOTICES.md](docs/THIRD_PARTY_NOTICES.md).
- **Contributing**: Development setup, coding style (`.clang-format`), and PR guidelines are in [CONTRIBUTING.md](CONTRIBUTING.md).
- **Security**: Security boundaries and vulnerability reporting instructions are in [SECURITY.md](SECURITY.md).
