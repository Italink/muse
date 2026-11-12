# 第三方依赖与对应源码

- **FFTW 3.3.9**：保留当前 double、单线程 scalar 静态构建所用源码，清理未使用的 generator、Autotools、MPI/threads、SIMD codelets、benchmark 与文档；配置 profile 说明见 [vendor 记录](../3rdparty/fftw3/README.md)。数值实现未修改，完整授权保存在 `3rdparty/fftw3/COPYING`；安装包中为 `share/licenses/spectrumengine/FFTW-COPYING`。发布包的源码压缩包包含所用源码及项目构建文件。
- **stb_vorbis**：固定上游版本、SHA256 和 MIT / Public Domain 双重授权选择见 [vendor 记录](../3rdparty/stb_vorbis/README.md)。安装包保留原 LICENSE。
- **Qt**：动态链接源码构建的 Qt。打包脚本从对应 Qt 源码复制完整 `LICENSES`，并保存安装树可用的 SBOM；manifest 记录 Qt 源码 commit。所用本机 Qt 来源为 [qt/qtbase](https://code.qt.io/qt/qtbase.git)，构建方式由用户已有 Qt 环境提供。Qt DLL 位于包内 `bin`，可按对应授权与构建条件替换。
- **Microsoft C/C++ Runtime**：发布包部署 MSVC redistributable runtime，授权随 Microsoft Visual Studio / Redistributable 许可提供；不修改其授权。
- **Zstandard**：本机 Qt6Core 使用 Miniforge 的 Zstandard 1.5.7 runtime。发布包递归收集该非系统 DLL，并附 [原始 BSD 授权](../3rdparty/zstd-runtime/LICENSE)，包内为 `zstd-LICENSE`。正式频谱静态库不依赖它。
- **测试素材**：自行合成的 Vorbis fixture 为 CC0，见 [fixture 说明](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Tests/fixtures/README.md)。用户的音乐和研究缓存不进入发布包。

本文件记录使用来源和包内授权位置，不改变原仓库或第三方代码的授权。发布包只在本机生成，本轮不创建外部 Release。
