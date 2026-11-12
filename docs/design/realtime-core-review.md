# 实时分析核心双轴审查

日期：2026-11-12。范围为核心 [#9](https://github.com/Italink/SpectrumEngine/issues/9)，不包含后续音源/Qt 任务 #10。

固定基线 `21e4deb457b38eeb7639bde4940cbc8b60020367`，首次审查快照 `8ff51d190026e801ba77b557fc0aa8f86263a062`。快照来自暂存工作树，未提前推进实现分支；Standards 与 Spec 分别由独立 agent 只读审查。

## Standards

硬性标准违反：0。新增文档使用中文并保留 English 术语，新增代码未发现中文注释。

判断性建议：1，possible Duplicated Code。新配置交接与旧 `setConfig()` 两处手写相同的四字段布局判定，后续若只更新一侧，可能使准备与应用阶段采用不同分类。并发所有权、析构生命周期、异常路径和实时资源交接未发现其他可证实问题。

处理：已提取共用 `requiresLayoutRebuild()`，新旧入口共享布局判定。Native 与 scalar 均重新通过统一接口、分配检查和旧频谱 oracle；ASan 的两项新接口检查也通过。

## Spec

确认缺陷：0。对照 #9、完整契约及 ADR，未发现要求缺失、范围扩张或可触发的逻辑错误。

`configuration()` 的 applied 与 target 可能来自稍有先后的时刻，契约未要求状态查询线性化；它不会污染要求一致的 `AnalysisFrame`。已在使用说明中明确这一点。

非阻塞测试建议：补充 reset 时未消费旧流事件的丢失断言，以及多控制线程修改同字段时的接受顺序断言。两项已补充，并随上述 Native、scalar、ASan 检查通过。

## 审查结果

Standards：0 项硬性违反，1 项维护性建议已处理；Spec：0 项确认缺陷，2 项覆盖建议已补齐。没有未解决审查发现。
