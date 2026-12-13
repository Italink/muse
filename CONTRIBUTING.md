# 贡献指南

欢迎参与 muse 的开发、缺陷修复、壁纸 / 挂件创作与文档改进。

## 开发环境

- 操作系统：Windows 10 / 11 x64
- 编译器与构建工具：MSVC 2022（Visual Studio Developer PowerShell x64）、CMake 3.25+、Ninja
- 构建 `apps/muse` 桌面宿主：Qt Framework 6.12.1 MSVC 2022 x64（含 Widgets、Network、WebChannel、Positioning、Declarative）与匹配的 Qt WebEngine 6.140.0 Extension
- 构建核心 C++ 库 `muse::muse`（`-DSPECTRUM_BUILD_DEMOS=OFF`）：不依赖 Qt
- 可选测试工具：Python 3（GUI 测试隐藏桌面封装）、Node.js（`settings-tree.js` 单元测试）

## 本地构建与测试

### 核心库与 Algorithm Console

```powershell
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
```

### muse 桌面应用

```powershell
.\tools\build-muse.ps1 -QtRoot <Qt 6.12.1 安装目录> -EnableTests
ctest --test-dir build/muse-qt --output-on-failure
```

## 编码与文档约定

- **代码格式**：自有 C++ 代码遵循根目录 [`.clang-format`](.clang-format)（4 空格缩进、Qt 风格换行大括号、指针/引用符号靠近变量名、PascalCase 文件名、私有头以 `Private.h` 结尾）。
- **语言规范**：文档、Issue 与 PR 描述使用中文，关键技术术语保留英文并遵循 [`CONTEXT.md`](CONTEXT.md) 中的 canonical terms；**代码中不写中文注释**。
- **参数与 UI 布局**：修改 Hub、Wallpaper Package 或 Widget Package 的参数声明与条件显示时，请先阅读 [`docs/agents/parameter-layout.md`](docs/agents/parameter-layout.md)。
- **架构决策**：涉及难以逆转的架构取舍时，查阅 [`docs/adr/`](docs/adr/) 并在必要时新增编号 ADR。

## 第三方依赖与许可证合规

- 本项目按 **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** 开源（见 [`LICENSE`](LICENSE)）。提交 PR 即表示同意将您的贡献按相同许可证对外发布。
- 引入任何第三方源码、库、字体、图标、Shader 或音视频素材时，必须：
  1. 确认其许可证与 `GPL-3.0-or-later` 兼容（禁止引入无开源许可的 Shadertoy 代码或受版权保护的第三方动漫/影视/音乐 IP）；
  2. 将上游许可证原文与版本/校验信息加入对应目录，并同步更新 [`docs/THIRD_PARTY_NOTICES.md`](docs/THIRD_PARTY_NOTICES.md) 与 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。

## 提交 Pull Request

1. 从 `main` 创建功能或修复分支，保持 commit 聚焦且信息清晰。
2. 确保本地新增或受影响的 CTest 全部通过，且未提交 `build/`、本机绝对路径或临时测试媒体文件。
3. 在 PR 描述中说明改动动机、验证方式及是否影响既有公共 API 或 Package Manifest 契约。
