# 分离结果通知与可视化传递延迟

2026-11-23。本轮直接实施 NN 输出完成唤醒与 Qt 合并通知，保持三个性能挡位、256柱、模型、谱形和采样率配置。未操作桌面或运行可见客户端。

## 实现

原先 Native controller 把结果放入输出队列后，SDK 主要由下一个 PCM 事件或20 ms等待超时继续推进。新增内部 output notifier：输出就绪、准备完成或出错时，在 controller mutex 之外唤醒 PcmReader 等待。stop同步等待controller退出，回调引用的PcmReader在此期间保持存活。

SDK新增独立于Qt的序列通知：`waitForUpdate(sequence, timeout)` / `interruptUpdateWait()`，状态、处理段、应用配置或输出有变化时唤醒等待者。序列跨start/stop单调，多个观察者各持自己的cursor；同一次变化不是一次性消费事件。通知表示应重新读取状态，不等于每个Feature都Ready。

Qt增加一个等待线程，只等待SDK通知，再经QueuedUpdate投递主线程事件。最多保留一个未处理通知，新的序列覆盖旧序列，主线程只消费最新状态。原UI定时器保留用于普通控件、混音和文件试听的时序；若定时器已经消费该序列，合并通知跳过重复刷新。主线程停止bridge、interrupt等待、join线程后才销毁模块和QObject。音频队列和节奏事件仍按原语义消费，通知不代替PCM。

`QueuedUpdate.h` 是实际使用的Qt合并模块；独立测试模拟GUI阻塞，1000次发布仅排一个通知，并验证最新序列、close、QObject销毁，以及消费期间到达的新通知。

## 新增测量边界

Native输出记录steady_clock readyAt，SDK记录consumedAt和analysisPublishedAt；Qt记录消费及paintEvent入口。source/sample clock与streamId语义不变。这些时间是进程内单调时间，不能当作WASAPI packet QPC、实际可听声音或屏幕扫描时间。

| 指标 | 测量范围 |
| --- | --- |
| nativeToSdkMs | 输出就绪到SDK取出该packet，可能包含前一个packet的DSP处理 |
| sdkToGuiMs | SDK后分析发布到GUI接收 |
| sdkToPaintMs | SDK后分析发布到paintEvent入口 |
| nativeToPaintMs | Native输出就绪到paintEvent入口，包含SDK后分析与传递等待 |

Qt只在status的source end与分析帧匹配时记录时间，并按实际paint序列取样，避免把旧时间戳配到新画面。未测像素显示或端到端声画同步。

## 同设置前后对照

本机RTX5090D/9950X，DirectML、0.4875 s FP16、每批1024 frames、附加上下文0、256柱；相同pipa文件无声回放，先积累0.5 s，再各测4 s。两轮均零input/output/transport drop。旧版为保留的静态链接二进制，两版均加入相同阶段时间戳。

| 软件阶段 | 原版p50 / p95 | 通知版p50 / p95 |
| --- | ---: | ---: |
| Native→SDK取出 | 1.934 / 3.399 ms | 0.0125 / 0.0212 ms |
| SDK→GUI接收 | 6.813 / 13.037 ms | 1.167 / 2.433 ms |
| SDK→paint入口 | 9.672 / 15.605 ms | 3.738 / 5.468 ms |
| Native→paint入口 | 15.087 / 21.321 ms | 7.248 / 8.914 ms |

Native→paint的中位数减少约7.84 ms、约52%；这不是总音频可视化延迟降低52%。有效paint时间样本140/147个，4 s实际NN调用171/172次。probe进程CPU约93.75%/90.63%单逻辑核心，差异不作为稳定省算结论；GPU占用未另测，不声称GPU占用下降。

之前的[观察窗研究](../research/audio-visualization-latency.md)中，256柱80 Hz固定相位幅度阶跃达到一半柱高约74 ms，这部分没有因通知改变。NN本身、采集、观察窗和屏幕延迟仍在。

## 失败样本与验证边界

短测存在明显处理耗时波动。一次NN唤醒检查出现输入丢弃，反向运行旧二进制也出现丢弃，原版单次处理峰值约42.9 ms，超过低延迟档23.2 ms周期。一次180 ms GUI停顿检查同时出现NN处理峰值69.2 ms，超过平衡档46.4 ms周期，输入丢弃39734 frames；该次连续性检查失败，保留原始记录，不计入上面的零drop对照。

该停顿检查的GUI通知上限仍为1，并发生合并；它不能证明真实音频在此负载下连续。为独立验证通知逻辑，增加不依赖GPU的1000次积压、最新序列、close、销毁和后续通知测试。通知优化不能补偿持续超预算的模型计算，输入仍按原有队列上限丢旧并计数。

检查结果：SDK多观察者、interrupt、无变化timeout、stop唤醒与非法timeout通过；既有18项回归通过41.97 s；提取合并模块后4项通知/Qt检查通过7.76 s。真实Qt三档切换、柱数、按需订阅、暂停、五轨录音、重启及4.041 s平衡档latest/continuous检查通过。独立NoQt安装消费者另验证序列等待与真实模型生命周期。

原始证据在ignored的build/visual-notification：baseline-paired、notify-paired、nn-wake-recheck、notify-balanced、notify-stall、qt-final、ctest.txt和notification-tests.txt。失败的baseline-recheck、nn-wake、gui-wake记录同样保留。短测不代表跨设备、持续负载或物理端到端延迟保证。
