# Domain docs

## 阅读入口

本仓库采用 single-context，覆盖 Windows 桌面壁纸的音频可视化。

探索代码前先读取根目录 `CONTEXT.md`；涉及架构选择时，再读取 `docs/adr/` 中相关 ADR。文件尚不存在时直接继续；有明确术语或实际决策需要记录时再创建。

## 文档布局

- `CONTEXT.md`：领域术语表。每个术语用一至两句话定义，只记录领域含义。
- `docs/adr/NNNN-<slug>.md`：架构决策，按编号递增；记录真实取舍及原因。
- 实现说明、构建步骤与任务计划分别放在对应文档或 issue 中。

当前目录结构中的 `engine/muse/` 和 `engine/musestems/` 分别是主库与分轨模块，`include/spectrum/` 是公共头文件，`examples/` 是使用示例，`3rdparty/fftw3/` 是随仓库提供的依赖；这些目录属于同一 context。

## 消费与维护规则

- 在 issue、分析、代码和测试中使用 `CONTEXT.md` 里的 canonical terms。
- 澄清术语后使用 `domain-modeling` 更新术语表；新定义应与源码行为核对。
- ADR 用于难以逆转、缺少背景会令人困惑、且存在真实替代方案的决定。
- 提议与既有 ADR 冲突时，明确引用对应 ADR，并说明重新讨论的原因。
- 历史实现只证明当前行为；记录原设计动机时，需要对应依据。
