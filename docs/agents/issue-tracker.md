# Issue tracker：GitHub

本仓库的任务与 spec 保存在 [Italink/SpectrumEngine 的 GitHub Issues](https://github.com/Italink/SpectrumEngine/issues)。使用 `gh` CLI 操作，显式指定 `--repo Italink/SpectrumEngine`。

## 常用操作

- 创建：`gh issue create --repo Italink/SpectrumEngine --title "<标题>" --body-file "<正文文件>"`。
- 读取：`gh issue view <number> --repo Italink/SpectrumEngine --comments`。
- 列出：`gh issue list --repo Italink/SpectrumEngine --state open --limit 100 --json number,title,body,labels,assignees`；按需增加 `--label` 或调整 `--state`，查询超过一页时使用分页。
- 评论：`gh issue comment <number> --repo Italink/SpectrumEngine --body-file "<评论文件>"`。
- 更新正文：`gh issue edit <number> --repo Italink/SpectrumEngine --body-file "<正文文件>"`。
- 更换状态标签：`gh issue edit <number> --repo Italink/SpectrumEngine --remove-label "<旧标签>" --add-label "<新标签>"`。
- 关闭：`gh issue close <number> --repo Italink/SpectrumEngine`；结论先通过评论记录。

多行正文写入 UTF-8 临时文件，再通过 `--body-file` 传入。发布结果中的任务引用使用 issue URL 或 `#<number>`。

## Skill 约定

- “publish to the issue tracker”表示创建 GitHub issue。
- “fetch the relevant ticket”表示读取 issue 正文、labels 和完整评论；必要时通过 `gh api --paginate` 获取全部评论。
- `to-spec` 与 `to-tickets` 生成的任务使用 `ready-for-agent`，并遵循各 skill 的发布步骤。
- 一张 implementation ticket 对应一个 issue；依赖优先使用 GitHub 原生 issue dependencies。

## Pull requests 作为 triage 入口

**PRs as a request surface: no.**

如以后改为 `yes`，triage 也处理外部 PR：用 `gh pr view`、`gh pr diff` 读取，`gh pr list` 查询；只纳入 `authorAssociation` 为 `CONTRIBUTOR`、`FIRST_TIME_CONTRIBUTOR` 或 `NONE` 的 PR。评论、标签和关闭分别使用 `gh pr comment`、`gh pr edit` 和 `gh pr close`。

GitHub Issues 与 PR 共享编号；引用 `#<number>` 的类型不明时，先用 `gh pr view` 判断，再按实际类型处理。

## Wayfinding operations

- **Map**：创建带 `wayfinder:map` label 的 issue，正文记录 Notes、Decisions-so-far 和 Fog。
- **Child ticket**：每项决策单独建 issue，使用 `wayfinder:<type>` label，type 为 `research`、`prototype`、`grilling` 或 `task`；通过 GitHub sub-issues 关联 map。若当前仓库不支持，在 map 正文维护 task list，child 正文写 `Part of #<map>`。
- **Blocking**：查询 blocker 的 database ID：`gh api repos/Italink/SpectrumEngine/issues/<blocker-number> --jq .id`。添加依赖：`gh api --method POST repos/Italink/SpectrumEngine/issues/<child-number>/dependencies/blocked_by -F issue_id=<blocker-database-id>`。这里使用 database ID。若依赖 API 不可用，在 child 正文顶部维护 `Blocked by: #<number>, #<number>`。
- **Frontier**：按 map 中的顺序查询 open children，跳过已有 assignee 或仍有 open blocker 的 issue。API 可用时，以 `issue_dependencies_summary.blocked_by` 判断尚未关闭的 blocker 数；使用正文依赖时逐个查询状态。
- **Claim**：工作前执行 `gh issue edit <number> --repo Italink/SpectrumEngine --add-assignee "@me"`。
- **Resolve**：发布答案评论后关闭 child，在 map 的 Decisions-so-far 中补充结论摘要和 child 链接。

`wayfinder:*` labels 按实际需要创建。
