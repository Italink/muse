# Qt 的 Zstandard runtime

本机源码 Qt 的 Qt6Core 动态链接 Zstandard，实际使用 Miniforge 的 `zstd 1.5.7 h534d264_7`。普通 C++ 频谱库不依赖 Zstandard；Qt 发布包需要把对应 `zstd.dll` 一起部署。

打包脚本通过原生导入表递归补齐非系统 DLL，不依赖最终机器的开发 PATH。这里只保留该已验证 runtime 的原始 BSD 授权，来自对应 conda package 的 `info/licenses/LICENSE`；不在 Git 中提交 DLL。上游为 [facebook/zstd v1.5.7](https://github.com/facebook/zstd/tree/v1.5.7)。
