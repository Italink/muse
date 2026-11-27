# 第三方依赖与对应源码

- **FFTW 3.3.9**：保留当前 double、单线程 scalar 静态构建所用源码，清理未使用的 generator、Autotools、MPI/threads、SIMD codelets、benchmark 与文档；配置 profile 说明见 [vendor 记录](../3rdparty/fftw3/README.md)。数值实现未修改，完整授权保存在 `3rdparty/fftw3/COPYING`；安装包中为 `share/licenses/muse/FFTW-COPYING`。发布包的源码压缩包包含所用源码及项目构建文件。
- **stb_vorbis**：固定上游版本、SHA256 和 MIT / Public Domain 双重授权选择见 [vendor 记录](../3rdparty/stb_vorbis/README.md)。安装包保留原 LICENSE。
- **Qt**：Algorithm Console 沿用本机源码构建 kit；muse 产品宿主固定使用官方 Qt Framework 6.12.1 正式版，动态链接并随包部署。产品包附主要许可原文和实际安装树的 SBOM，对应源码入口与构建记录见 [Qt 依赖说明](../3rdparty/qt-release/README.md)。Qt DLL 可按兼容性与对应授权条件替换；迁移并不改变各依赖的授权。
- **Microsoft C/C++ Runtime** 使用 Microsoft 的授权。Algorithm Console 与新的 Qt 产品包均随包部署 MSVC Runtime；也可安装官方 [Visual C++ x64 Redistributable](https://aka.ms/vc14/vc_redist.x64.exe)。
- **Qt WebEngine / Chromium**：产品宿主使用与 Qt 6.12.1 匹配的独立 WebEngine Extension，动态链接 Qt DLL，随包部署子进程和资源。实际依赖、构建编号、主要许可和对应源码入口见 [依赖记录](../3rdparty/qt-release/README.md)。打包时附同一构建的官方第三方 Attributions，并复制 Qt SBOM；产品不再链接 WebView2 Loader。
- **nlohmann/json 3.12.0** 用于解析 Wallpaper Manifest 和设置。预览 ZIP 附 MIT 许可，源码 ZIP 包含构建所用的单头文件。 [上游许可](https://github.com/nlohmann/json/blob/v3.12.0/LICENSE.MIT)
- **ONNX Runtime 1.24.4 / DirectML 1.15.4**：可选原生 Stems module 动态加载 DLL，Qt 通过正式接口调用；构建使用固定 NuGet 包与 SHA256，依赖获取逻辑位于 `engine/musestems/native/cmake/`。ORT 为 MIT，DirectML 按其 Microsoft 包内许可再分发，完整 LICENSE / ThirdPartyNotices 随 `bin/stems/runtime/licenses/` 保留。用户端不包含 Python / PyTorch 分析 runtime。
- **SCNet**：官方源码固定为 `starrytong/SCNet@5d95bf96b19c3eede63248d171efeca8e3abb948`，©2024 starrytong，MIT。作者在[权重许可答复](https://github.com/starrytong/SCNet/issues/35#issuecomment-4999873539)中明确 released pretrained weights 与 ONNX 转换再分发均可按 MIT；模型包保留原 LICENSE、答复快照与权重/转换 hash。内部 real-valued DFT 导出 adapter 参考 `demixr/scnet-executorch`，©2026 Demixr contributors，MIT，保留对应归属。
- **HT-Demucs 研究参照**：Demucs 代码为 MIT，权重许可不能由代码许可推导；作者对 HT v4 的[研究用途声明](https://github.com/facebookresearch/demucs/issues/508#issuecomment-1663033356)和维护仓库说明随本机研究包保留。SCNet 用户端候选包不包含 HT 权重或其派生模型。
- **Zstandard**：本机 Qt6Core 使用 Miniforge 的 Zstandard 1.5.7 runtime。发布包递归收集该非系统 DLL，并附 [原始 BSD 授权](../3rdparty/zstd-runtime/LICENSE)，包内为 `zstd-LICENSE`。正式频谱静态库不依赖它。
- **测试素材**：自行合成的 Vorbis fixture 为 CC0，见 [fixture 说明](https://github.com/Italink/muse/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Tests/fixtures/README.md)。用户的音乐和研究缓存不进入发布包。
- **Zippy Zaps Shader**：`examples/wallpaper/zippy-zaps.frag` 基于 SnoopethDuckDuck 的 [Shadertoy 原作](https://www.shadertoy.com/view/XXyGzh)及明确署名的 [MisterRooster OpenGL 移植](https://github.com/MisterRooster/ogl-gui-starter/blob/ec0160506ce5330dc2a9f106f6a55648dd696ed3/src/shaders/lightningStorm.frag)。原移植声明“All rights belong to SnoopethDuckDuck”，本地 Demo 保留作者及来源，增加 WebGL2 与音频响应适配，不对原 Shader 另行授予许可。范围与改动见 [Demo 说明](../examples/wallpaper/README.md)。

Windows 预览 ZIP 包内的第三方授权位于 `licenses/`，对应构建源码位于 `muse-source.zip`。Stems 版本的模型和 Runtime 授权位于 `stems/`。

## 挂件多尺度辉光滤波核

`widgets/now-playing/spectrum-gpu.js` 的降采样 / 上采样滤波核参考并修改自 pmndrs/postprocessing（zlib 许可）。上游固定 revision、修改说明与完整原始许可保存在 `widgets/now-playing/THIRD_PARTY_NOTICES.md`，随 Widget Package 和应用资源一起分发。不直接复制 Froyok 文章或 LearnOpenGL 中未确认适用许可的源码。
