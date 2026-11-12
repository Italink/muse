# 音频测试素材

`confirmed-spectrum.csv` 是从清理前的独立研究原型生成的固定 oracle，来源 commit [`a38de3c`](https://github.com/Italink/SpectrumEngine/commit/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e) 的 `Demo/SpectrumMotionPrototype/MotionAnalyser.cpp`。原型采用已确认第 20 号“变窗 · 重叠覆盖”分支，默认效果、44.1 kHz stereo、左声道 Rock、右声道 Sparse，每次输入 256 frames，共 345 hops。

该文件保留 2048 samples warmup 后的全部 338 帧，每帧包含样本位置、音频时间、RMS、电平适应和 64 柱高度，以 17 位有效数字保存。仓库通过 `.gitattributes` 固定 LF 换行，SHA256 为 `BAB37F8489C2CD131374962A02C2551DBEF004429BF552F5EB379F551FE57DB4`；最初 Windows 生成文件使用 CRLF，原始 SHA256 为 `49305C6ECB1FE70D03CB1901F91C5E5F008A22857C614492EEAB7C8D12D89CAE`，两者数值内容相同。原型输出在删除原型之前生成，并非由被测正式分析器生成；测试使用 `support/synthetic-audio.h` 中保留的同一合成输入重放，逐帧容差仍为 `1e-12`。

`tone.ogg` 是自行生成的 1.2 秒、44.1 kHz、单声道 440 Hz 正弦测试音，PCM16 峰值为 5000，使用 FFmpeg/libvorbis quality 3 编码。合成测试音及编码文件以 CC0 提供，不包含用户音乐。

该文件只用于通过公共音频会话验证 Ogg 解码、播放位置和格式；普通 CTest 不需要安装 FFmpeg，也不依赖系统输出设备。FFmpeg 只用于生成这个固定 fixture。
