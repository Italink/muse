# 统一会话交付双轴审查

日期：2026-11-12。任务 [#10](https://github.com/Italink/SpectrumEngine/issues/10)，固定基线 `e8997f5c67398260ae4cb11554536e35e91ac451`，初始候选 `4d3f1fd`，修复候选 `d40247c`。两个独立 review agents 分别检查 Standards 和 Spec，使用 `git diff e8997f5...HEAD`；审查后由主 agent 汇总并验证修复。

## Standards

0 项确认违规，0 项需报告的 smell。

已核对 AGENTS.md、领域术语及三个 ADR。新增文档使用中文、关键术语保留 English，代码未新增中文注释；Qt 直接使用统一 reader、Source 和 ConfigPatch。

重点核查未发现 metadata 生命周期问题：publisher 独占修改引用计数，reader 持有的 cell 阻止 descriptor 回收，帧覆盖只调整计数，字符串销毁留在源状态变化的非实时路径。稳定 feed 不取得会话控制锁；兼容 snapshot 使用独立 reader 与锁，不增加 DSP 计算。

增量复核 `d40247c`：0 项 Standards 问题。状态更新发生在同一 worker、首次 feed 之前，只写标量与 `optional<PlaybackFrame>`，未引入控制锁或动态资源释放。新增测试使用独立 reader，并通过 RAII 确保 observer 退出和 join，符合线程契约。

## Spec

初审发现 1 项确认缺陷，无新增算法或明显 scope creep。

**P2：恢复播放时，最初几个分析帧保留错误的暂停标记。** 文件 worker 先调用 `feed()`，之后才清除 core 中的 `playback.paused`；每 hop 已更新为 Running 并推进位置，却仍保留暂停标记。并发 reader 可以观察到不一致截面，违背“一次读取属于同一发布截面”的契约。

修复 `d40247c` 在暂停状态变化时、首次 feed 前更新 core 的 input/playback presentation。新增公共回归测试使用独立快速 reader 连续观察 16 次暂停→恢复；修前失败，修后通过。独立复核确认原 P2 已解决，整个范围未发现新增 Spec 缺陷。

其余所查要求已实现：统一 reader、目标 patch 合并、库内 Tick 应用、跨流配置与事件边界、元数据持有安全、兼容适配及 Qt 新接口接入。

Standards：0 项问题；Spec：1 项已修复、0 项未解决确认缺陷。代码审查不替代运行验证，Native/scalar/ASan、SDK、真实捕获与部署结果见[交付记录](realtime-session.md)。
