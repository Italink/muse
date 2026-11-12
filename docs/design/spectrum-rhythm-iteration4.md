# 第四轮：从局部谱幅跟随转向共同重音动作

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](repository-cleanup.md)。

日期：2026-11-11。用户指出现有方案与 AE 视频在节奏动感上仍有明显差距，并把当前唯一素材改为 [YouTube cT2nu16IB3g](https://www.youtube.com/watch?v=cT2nu16IB3g)。本轮针对实际驱动路径做了源码审计、同视频比较和算法实验，未把“已经有弹簧”当作问题解决。

后续审计和当前页面已进入[第五轮](spectrum-rhythm-iteration5.md)；本文保留第四轮的实现与比较基点。

## 对比与缺口

实际查看新视频的连续抽帧：开头约 2.7 秒静音，之后几处主峰有明显的突起和回收，其他位置大部分时间接近基线；采用上下双向柱体，并有发光尾部。不能由这些画面直接断言作者使用了哪种重音检测器或内部弹簧。

原有路径的问题有明确代码依据，详见[结构审计](../research/rhythm-structure-audit.md)：

- 虽然 `analyse()` 已计算全局重音，第三轮的 `rhythmStudy` 高度路径并未使用它；各频区独立触发，没有共同的主要动作尺度。
- 局部冲击高度仍主要来自当前谱幅。事件期间的目标展开后约为 `magnitude^0.75 * regionPeak^0.25 * eventStrength`，因此保留很强的频谱跟随。
- 弹性确实有速度和阻尼，但其用途是追随不断变化的局部目标；没有事件直接注入运动速度的路径。
- 事件检测和谱形共用一份 FFT；原来的约 16 ms 历史跟随不是独立短窗声音分析。

这些是实现结构上的缺口，不是找到了一个遗漏安装的 AE 插件，也没有取得当前视频的 AE 工程。参考来源仍是审计中列出的 Sound Keys 触发/独立 falloff、Dan Ebberts 的声音触发动作、projectM 相对背景和 Gist 正向变化。

## 本轮实际实现

保留原来的三种内部输出作为历史基线，另外加入两种共同动作。网页仅显示下表三行，全部使用新 YouTube 视频、相同 40–12000 Hz / 64-band log 布局和上下双向画法：

| 网页行 | 实现 | 比较意义 |
| --- | --- | --- |
| 上一版 · 局部弹性 | 原有第 2 号输出，代码行为保留 | 保留用户实际看过的比较基点 |
| 共同重音 · 弹性跟随 | 较慢变化的相对谱形权重，乘一个共同的弹性动作尺度 | 检查共同动作与谱形解耦的作用 |
| 共同重音 · 冲击弹性 | 与上一行共用谱形和触发；事件直接激励弹簧速度，随后自由衰减 | 检查独立的起跳、回收和轻微回弹 |

具体变化位于 [MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp)：

1. 每个 hop 累计原始各声道的平方能量，再计算 RMS；另有 180 Hz 单极低通的低频能量。短包络时间常数为 8 ms，背景参考约 65 ms，44100 Hz 下 hop 约 5.8 ms。使用当前及过去样本，不从未来音频取峰。
2. 根据相对背景的总能量与低频上升生成共同强调程度，加触发滞回、100 ms 最短间隔和输入门。它选择声音强调，不输出 BPM 或音乐拍网格；49 次响应也不代表人工标注的 49 个拍点。
3. 邻峰谱形先归一化为相对权重，再以约 35/160 ms 更新其形状。动作强度由共同事件决定；弱段可以收落，不要求每帧逐柱高度都等于原始谱幅。
4. “弹性跟随”用共同衰减包络作目标。“冲击弹性”在触发时增加速度，按欠阻尼系统的解析解更新；两者保持相同阻尼和频率设置。速度激励按单次脉冲的理论峰值标定，随后不再用持续音量顶住位置。

本次没有按原视频画面反推每帧柱高，也没有将发光、背景或颜色加入算法效果的判断。

## 验证结果

对同一个 YouTube 文件，重新编译并运行 `afffbf2` 的历史采集器，与当前实现的旧第 0–2 号输出逐柱比较：**最大绝对差为 0**。因此网页的“上一版”是真正保留的旧输出。

完整音轨约 29.118 秒。共同检测产生 49 次响应，所有输出均有限；新增两行没有发生目标截顶。2.8 秒后比较最大柱高的 P10/P90，上一版约 0.019，共同弹性跟随约 0.024，冲击弹性约 0.014。该比例仅说明间隙，不能代替节奏感或触发准确率评价。

![同视频的三种动作及共同控制量](../research/figures/rhythm-iteration4-motion.png)

曲线显示，冲击弹性会在动作后回收，带符号的内部位移还会越过平衡位置；共同目标跟随仍可能因包络连续而拖在较高位置。它们是可试听的不同机制，未证明哪一行已经达到 AE 的观感。

数值与源码哈希见 [rhythm-iteration4-results.json](../research/experiments/rhythm-iteration4-results.json)；视频来源、文件哈希和网页数据见 [video-motion-results.json](../research/experiments/video-motion-results.json)。原音视频和 CSV 仅缓存于 ignored 的 `build/research/`。

## 运行与复现

打开视频对比页面（历史生成文件 `build/research/rhythm-motion/rhythm-comparison.html`），播放、暂停、拖动和循环都使用同一个视频时钟。页面只保留当前 YouTube 视频，其他素材未加入本轮。

Qt 仍可从 `Demo/SpectrumMotionPrototype/run.ps1` 启动，同样提供旧局部弹性、共同目标跟随与冲击弹性三行。采集器编译方式见[第三轮记录](spectrum-rhythm-iteration3.md)，当前视频的采集和页面生成命令为：

```powershell
& build/research/rhythm-motion/capture.exe build/research/youtube-cT2nu16IB3g/reference.mp4 build/research/rhythm-motion/youtube-cT2nu16IB3g.csv 1 600
python docs/research/experiments/rhythm-motion-report.py
```

图表与基线差异检查由 [rhythm-iteration4-analysis.py](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/rhythm-iteration4-analysis.py)生成，需先将历史采集结果保存为 `build/research/rhythm-motion/youtube-cT2nu16IB3g-baseline.csv`。

## 尚未解决的差距

当前视频中主峰的频率位置、峰宽与不同峰的力度关系，仍与原型的全频 log 谱形不同。选频、频带权重及谱形重构需要单独比较，尚未确定作者的频率范围。共同动作也可能让本来应独立的音色过度同步；本轮没有人工标注的重音真值，不把输出更尖或间隙更低等同于最终完成。
