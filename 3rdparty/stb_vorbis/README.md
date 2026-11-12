# stb_vorbis

用于正式 AudioSession 的内置 Ogg Vorbis 解码，不依赖 Windows Media Foundation 的 Ogg codec。

- 上游：https://github.com/nothings/stb
- 固定 commit：`4e9b368bfc071e97206ea5c6adba68dd0cbf8897`
- 文件：`stb_vorbis.c`，上游版本标记 v1.22，原样保留。
- 源码 SHA256：`4c7cb2ff1f7011e9d67950446b7eb9ca044f2e464d76bfbb0b84dd2e23e65636`
- 授权：上游提供 MIT / Public Domain 双重选择；见原始 [LICENSE](LICENSE) 和源码尾部。

`stb_vorbis_impl.cpp` 只负责以 C++ 编译实现；使用方以 `STB_VORBIS_HEADER_ONLY` 引用声明。文件以 Windows 宽字符路径打开，再把 `FILE*` 交给解码器，支持中文文件名。

本项目启用常见单逻辑流 Ogg Vorbis 的单声道和双声道路径；多声道 Ogg 显式拒绝。Ogg Opus、旧式 Vorbis floor 0、拼接的 chained Vorbis 不在本路径的支持范围内。上游还声明开头的 lossless sample-truncation 不受支持；不能将任意 Vorbis 文件的起始裁剪都承诺为 sample-exact。
