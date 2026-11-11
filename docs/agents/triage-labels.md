# Triage labels

Matt skills 的五种 canonical roles 与本仓库 labels 一一对应。

| Canonical role | GitHub label | 含义 |
| --- | --- | --- |
| `needs-triage` | `needs-triage` | 等待维护者评估 |
| `needs-info` | `needs-info` | 等待报告者补充信息 |
| `ready-for-agent` | `ready-for-agent` | 需求与验收条件明确，可交给 agent 实现 |
| `ready-for-human` | `ready-for-human` | 需要人工实现 |
| `wontfix` | `wontfix` | 已决定不处理 |

这些 labels 表示当前 triage 状态；切换状态时移除旧的状态 label，保留 `bug`、`enhancement` 等分类 label。

按需创建缺失的 labels，保留仓库中已有的同名 label。运行 `triage` 时，发帖与分类规则以该 skill 为准。
