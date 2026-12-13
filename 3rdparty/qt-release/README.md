# Qt 正式版依赖

muse 产品宿主动态链接 Qt Framework **6.12.1** 和 Qt WebEngine **6.140.0**，不再使用本机 `qtbase-dev` 的 6.13 开发版。WebEngine 为独立分发的 Extension；本次同时固定其 CMake package 版本，避免误用旧 6.12.0 二进制。

本次验证使用官方仓库 `qt6_6121_msvc2022_64` 的 Framework，以及 Extension 仓库 `qtwebengine/6120/61400/msvc2022_64`、构建编号 `202611110526` 的 WebEngine。较早 `202607081027` 构建会从 QtGui 引用不匹配的 `QAccessibleInterface` 构造函数符号，导致加载失败 `0xc0000139`，不能与本次 Framework 混用。

- [Qt 6.12.1 发布说明](https://www.qt.io/blog/qt-6.12.1-released)
- [Framework 二进制仓库](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/)
- [WebEngine Extension 二进制仓库](https://download.qt.io/online/qtsdkrepository/windows_x86/extensions/qtwebengine/6120/61400/msvc2022_64/)
- [WebEngine 独立发布机制](https://www.qt.io/blog/new-release-cadence-for-qt-webengine-and-qt-pdf)
- [Qt 对应版本源码与许可](https://code.qt.io/cgit/qt/qtbase.git/tree/?h=v6.12.1)
- [Qt 各模块源码](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/)

`LICENSES/` 保留 Qt 主许可原文及 Qt 6.12.1 实际部署模块 SBOM 涉及的内置第三方库许可原文（含 IJG / libjpeg、libpng、Zlib、FreeType、PCRE2、HarfBuzz、Unicode 等）。打包时按实际部署模块筛选复制 Qt 安装树的 SBOM，并附同一 WebEngine 构建的官方文档包中的全部 `qtwebengine-3rdparty-*` 声明；不从其他版本复制 Chromium 声明。Qt DLL、插件、WebEngine 子进程与资源均随包部署，可在兼容 ABI 和授权条件下替换。对外正式发布二进制包时，请同步提供对应版本 Qt 6.12.1 与 Qt WebEngine 6.140.0 的源码获取方式。
