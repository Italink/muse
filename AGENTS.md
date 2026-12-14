# muse

## 协作约定

文档使用中文，关键术语保留英文，代码中不要出现中文注释。

## Agent skills

### muse 设计

用户让 Agent 为 muse 设计或改版作品、界面（包括“做一张壁纸”“做个挂件”）时，先使用 [muse-design](.agents/skills/muse-design/SKILL.md) 与用户讨论；有参考也一样。仅操作宿主或按指定值调参不走设计访谈。

### Issue tracker

任务与 spec 使用 GitHub Issues（`Italink/muse`）；创建、读取或更新任务时，读取 [issue-tracker.md](docs/agents/issue-tracker.md)。

### Triage labels

使用 Matt 默认的五种 triage labels；分类任务或切换任务状态时，读取 [triage-labels.md](docs/agents/triage-labels.md)。

### Domain docs

采用 single-context；探索代码、澄清术语或记录架构决策前，读取 [domain.md](docs/agents/domain.md)。

### 参数布局

修改 Hub、Wallpaper 或 Widget 的参数与条件显示时，读取[参数布局原则](docs/agents/parameter-layout.md)。

### Hub 页面布局

修改 Hub 页面容器、导航页头或子页面排版时，读取[Hub 页面布局原则](docs/agents/hub-layout.md)。
