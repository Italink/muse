# 音频测试素材

`tone.ogg` 是自行生成的 1.2 秒、44.1 kHz、单声道 440 Hz 正弦测试音，PCM16 峰值为 5000，使用 FFmpeg/libvorbis quality 3 编码。合成测试音及编码文件以 CC0 提供，不包含用户音乐。

该文件只用于通过公共音频会话验证 Ogg 解码、播放位置和格式；普通 CTest 不需要安装 FFmpeg，也不依赖系统输出设备。FFmpeg 只用于生成这个固定 fixture。
