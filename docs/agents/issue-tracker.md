# Issue tracker: GitHub

本仓库的 issue 与 spec 记录在 GitHub Issues：`Coh1e/unsleep`。全部操作用 `gh` CLI。
在克隆目录内运行 `gh` 时会自动推断仓库。

## 本仓库约定

- 产品行为、边界与验收规则以 `SPEC.md` 为准。issue 承载任务状态、验证证据与讨论，
  不替代规格，也不充当第二份需求文档。
- 改行为先改 `SPEC.md`。在 issue 里谈成的结论要回写 `SPEC.md`，或补一条 `docs/adr/` 记录，
  否则不计入契约。
- issue 正文写明它对应验收矩阵里的编号（E1、C1–C5、W1–W4），验收报告按
  `SPEC.md` §1 区分四类结果：静态检查、历史结果、本轮实际运行、未运行。

## Conventions

- **Create an issue**: `gh issue create --title "..." --body "..."`。多行正文用 heredoc。
- **Read an issue**: `gh issue view <number> --json number,title,body,labels,comments`。
- **List issues**: `gh issue list --state open --json number,title,body,labels,comments --jq '[.[] | {number, title, body, labels: [.labels[].name], comments: [.comments[].body]}]'`，
  配合 `--label` 与 `--state` 过滤。
- **Make an issue a sub-issue of a parent**: `gh issue create --parent <parent> ...`，或事后
  `gh issue edit <parent> --add-sub-issue <child>`（`gh` 2.94+）。旧版 `gh`：
  `gh api --method POST repos/<owner>/<repo>/issues/<parent>/sub_issues -F sub_issue_id=<child-db-id>`
  （用 **database id**，见下方 **Blocking**）。没有 sub-issue 能力时，在子 issue 正文顶部写
  `Part of #<parent>`。
- **Blocking**: GitHub 原生 issue dependencies 是唯一可见的表示。用
  `gh issue create --blocked-by <n>,<n> ...` 或 `gh issue edit <child> --add-blocked-by <blocker>`
  （`gh` 2.94+）加边。旧版 `gh`：
  `gh api --method POST repos/<owner>/<repo>/issues/<child>/dependencies/blocked_by -F issue_id=<blocker-db-id>`，
  其中 `<blocker-db-id>` 是阻塞方的数字 **database id**（`gh api repos/<owner>/<repo>/issues/<n> --jq .id`，
  不是 `#number`，也不是 `node_id`）。原生能力不可用时，回退到子 issue 正文顶部的
  `Blocked by: #<n>, #<n>`。全部阻塞项关闭后该 issue 才可开工。
- **Count open blockers**: `gh api repos/<owner>/<repo>/issues/<n> --jq .issue_dependencies_summary.blocked_by`
  （只数未关闭的阻塞项；0 表示可以开始）。`gh issue view <n> --json blockedBy` 会连已关闭的
  一起列出，需过滤：`--jq '[.blockedBy.nodes[] | select(.state == "OPEN")] | length'`。
- **Comment on an issue**: `gh issue comment <number> --body "..."`。
- **Apply / remove labels**: `gh issue edit <number> --add-label "..."` / `--remove-label "..."`。
- **Close**: 先用 `gh issue comment <number> --body "..."` 写下说明，再 `gh issue close <number>`。
  对已关闭的 issue，`gh issue close --comment` 会丢掉评论但仍然返回 0。

只往用户自己的仓库建 issue，不要往 `mattpocock/skills` 建。
在 fork 里 `gh` 可能默认指向 upstream 父仓库，所以每次会话第一次 `gh issue create` 之前，
先用 `gh repo view --json nameWithOwner` 确认目标，不是本仓库就问用户。

## Pull requests as a triage surface

**PRs as a request surface: no。** _（若本仓库把外部 PR 当作需求入口，改成 `yes`；`/triage` 会读这个开关。）_

设为 `yes` 时，PR 走与 issue 相同的标签和状态机，用对应的 `gh pr` 命令：

- **Read a PR**: `gh pr view <number>`，然后 `gh pr view <number> --comments`（非 TTY 下
  `--comments` 只打印评论、不打印正文），diff 用 `gh pr diff <number>`。
- **List external PRs for triage**: `gh api --paginate 'repos/{owner}/{repo}/pulls?state=open' --jq '.[] | select(.author_association | IN("OWNER","MEMBER","COLLABORATOR") | not) | {number, title, author: .user.login, author_association, labels: [.labels[].name]}'`.
- **Comment / label / close**: `gh pr comment`，`gh pr edit --add-label`/`--remove-label`，`gh pr close`。

GitHub 的 issue 和 PR 共用一套编号，所以裸 `#42` 可能是任意一种：先 `gh pr view 42`，
失败再 `gh issue view 42`。

## When a skill says "publish to the issue tracker"

建一个 GitHub issue。

## When a skill says "fetch the relevant ticket"

按上面的 **Read an issue** 读取。

## Wayfinding operations

供 `/wayfinder` 使用。**map** 是一个 issue，ticket 是它的 **child** issue。

- **Map**: 单个带 `wayfinder:map` 标签的 issue，正文承载 Notes / Decisions-so-far / Fog。
  `gh issue create --label wayfinder:map`。
- **Child ticket**: 作为 GitHub sub-issue 挂到 map 上（见 **Make an issue a sub-issue of a parent**）。
  没有 sub-issue 能力时，把子 issue 加进 map 正文的任务列表，并在子 issue 顶部写 `Part of #<map>`。
  标签用 `wayfinder:<type>`（`research`/`prototype`/`grilling`/`task`）。认领后指派给驱动的开发者。
- **Blocking**: 见上方 **Blocking**。
- **Frontier query**: 列出 map 下未关闭、无 assignee、无未关闭阻塞项的 sub-issue，按 map 顺序取第一个。
  `gh api --paginate repos/{owner}/{repo}/issues/<map>/sub_issues --jq '.[] | select(.state == "open" and (.assignees | length) == 0 and .issue_dependencies_summary.blocked_by == 0) | "#\(.number) \(.title)"'`。
  没有 sub-issue 能力时改读 map 的任务列表，去掉有 assignee 的、以及 `Blocked by` 行里还有未关闭项的。
- **Claim**: `gh issue edit <n> --add-assignee @me`，这是本会话的第一次写操作。
- **Resolve**: `gh issue comment <n> --body "<answer>"`，然后 `gh issue close <n>`，
  再把上下文指针（gist 加链接）追加到 map 的 Decisions-so-far。
