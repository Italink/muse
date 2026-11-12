# FFTW 3.3.9 构建子集

本目录来自仓库原有 FFTW 3.3.9 vendor tree，上游为 [FFTW](https://www.fftw.org/)。清理前完整快照位于 commit [`a38de3c`](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/3rdparty/fftw3)。原始 `COPYING`、`COPYRIGHT`、`AUTHORS` 与源码内版权信息保留。

本项目只使用 double precision、单线程、scalar FFTW 静态库；SpectrumEngine 自身的 AVX2 音调核是独立实现，不依赖 FFTW 的 SIMD build。这里保留该构建所用的 API、kernel、DFT/RDFT/REODFT、scalar codelets 和配置/package 模板，不修改这些数值实现。

移除内容包括上游 codelet generator、Autotools、文档、benchmark、MPI/threads、未启用的 SIMD codelets 和其他未参与当前构建的文件。CMake 仅配置本项目实际使用的固定 profile，不再暴露已删除模块的选项；重新生成 codelets 或使用其他 FFTW profile 应从上游完整源码进行。

当前保留的构建子集包含完整可编译源码及 GPL 授权信息，部署包会同时提供所用源码。配置沿用原 feature/type probes；清理前后逐帧频谱 oracle、scalar/AVX2 和 ASan 检查用于验证输出不变。
