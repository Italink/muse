# Native 分轨改动双轴审查

日期：2026-11-16。参照 `2b73979cebe49a68246cb03f310c50dc8245a2ab` 留档，评审当前未提交的 Native WIP。使用临时 Git index 捕获实际新增与修改文件，原 index 未改；patch 与文件清单位于 `build/overnight-stems/review/`。Web 相关既有用户改动排除在判断之外。

## Standards

硬违规：未发现。已核对 AGENTS.md、domain.md、CONTEXT.md 与 ADR 0001–0004，未见有界队列、丢弃计数、流时钟隔离及 Pimpl 边界的明确违例。

判断性建议：possible Primitive Obsession。`StemPanel::poll` 将 typed `Output` 转成 `QJsonObject metadata`，再传入 `receive(metadata, QByteArray::fromRawData(...))` 并重新按键读取。可在后续直接传 typed output，只在录制与诊断边界序列化。该项不是阻断；当前保留与录制事件相同的字段入口，不以未测量的微小分配成本扩大本轮重构范围。

## Spec

可确认的漏实现、无依据扩展或伪实现：0。

“Qt 客户端自身完成分轨，不依赖 Python runtime”对应进程内 worker、Native DLL 与部署路径；“可以设置质量挡位”和独立音轨调试对应模型、精度、K、附加上下文、试听与分段录制。generation / streamId / epoch 校验，以及暂停、配置重置路径，未发现确定的旧结果发布缺陷。

最初评审时尚未验收：“持续验证六小时”仍在进行；后续由用户暂停，未完成六小时。“中低端机器友好”没有完整目标设备矩阵，不能把本机高端硬件上的结果泛化为所有机器的保证。后续证据与失败记录见[验证与迭代记录](native-stems-overnight.md)。

Standards：0 项硬违规、1 项非阻断判断；Spec：0 项可确认缺陷，持续运行与设备边界继续验证。

## Qt soak 修复复审

在加入真实 Qt 停顿回归后，对 `NativeStemController`、`StemPanel` 与 Qt harness 再次分轴只读复审。

Standards：0 项新增硬违规。move-only PCM reader 只由原生 worker 消费；`stop()` join 后释放，异常退出同样释放；`ExampleWidget` 先销毁 `StemPanel` 再销毁 Session。随 K 调整的有界输入、16-hop 输出，以及 generation / streamId / epoch 校验保留。既有 typed Output 经 JSON 中转的 possible Primitive Obsession 仍是非阻断判断。

Spec：0 项新增确定缺陷。移出 UI 的 PCM 读取与随周期调整的缓冲直接对应已复现的实时丢帧，属于本轮优化范围；暂停、恢复与切流继续拒绝旧 generation 和旧 source time。六小时窗口尚未结束，中低端设备覆盖仍有限，CPU 超轻量档继续标为实验。

## 低延迟与 CPU 预设复审

Standards：0 项新增硬违规或确定的生命周期 / 信号递归问题。latest 模式仅合并显示帧，音频分析和录制仍连续；试听切换清空显示队列并停止旧 Monitor。Qt 启动、CLI、恢复默认共用 `DemoDefaults.h` 的 response=8。原有 typed Output 经 JSON 中转的建议保持非阻断。评审提出的旧挡位名称、过载提示与试听时序说明已同步到部署文档。

Spec：初次 CPU 预设复审发现显式 CPU 请求在离开预设时被旧 GPU 设置覆盖；回归先失败，`setProvider` 保存显式 CPU 后修复。最终只读复审无新增确定问题：latest 直显、相邻两 hop 峰值合并、独轨试听恢复 timestamp-paced 路径一致；CLI `--stem-hops` 在模型预设后重新应用。最终复审不运行程序、GPU 测试或桌面控制。

该轮 Standards 新增硬违规 0，Spec 最终未解决确定缺陷 0；CPU 实时性和真实中低端硬件覆盖仍有限。
