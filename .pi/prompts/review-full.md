---
description: 跨设计方案 / 技术方案 / 代码的 review/fix loop（调用 pi-subagents 的 review loop）
argument-hint: "[focus or target] [max-rounds]"
---

用 `subagent` 工具，对本插件（当前目录 `Plugins/WeaponAnimPlugin`）的本次改动跑一轮 **parent 编排的 review loop**：同时 review 设计方案、技术方案和代码。保持 parent 会话作为循环控制器和最终决策者；子 subagent 只拿到具体角色任务，不自己派生子 agent、不自己管循环。

默认 review 目标 = 当前未提交的改动（`git diff HEAD`，含 staged / unstaged / untracked），包含三份东西：

- 设计方案：`Docs/Design/WeaponAnimator.md` 的改动
- 技术方案：`Docs/Tech/WeaponAnimator技术方案.md` 的改动
- 代码：`Source/WeaponAnimPlugin/` 的改动（`Public/` + `Private/`）
- 附带：`AGENT.md` 里的不变式/硬规则改动

若 `git status` 干净，则 review 最近一次提交的改动。review 前先自己看一眼 `git status` / `git diff --stat` 确认目标范围；若下面给了 focus 或 target，就按它收窄范围，不要擅自扩大。子 agent 必须带 `cwd` = 当前目录。

默认最多 **3** 轮 review（用户明确给了其它上限则用那个数）。每轮 = 一个 worker pass 之后，由 fresh-context reviewer 检查当前 diff；一轮从 reviewer 启动算起。

## 每轮：三个 fresh-context reviewer 并行（同一轮）

三个角度都要覆盖，且**并行**启动，各自独立阅读仓库、相关文档、`AGENT.md` 硬规则与当前 diff，不依赖主会话历史，不修改任何文件：

1. **design-reviewer（设计方案）** —— 读 `Docs/Design/WeaponAnimator.md` 的改动（及它引用的现有设计上下文）：
   
   - 方案是否符合**表现预期**（玩家/画面实际会看到什么）；
   - 各个模块/机制**能否解决它对应的问题**（逐个对照它要解决的问题）；
   - 方案本身是否合理（数学/语义/不变式是否自洽，有没有自相矛盾或自造概念）；
   - **策划配置复杂度**：需要策划在 DA / 详情面板里配多少东西、是否反直觉、是否容易配错；
   - **有没有更简单、更优雅的方案**能解决同样的问题（如果存在，给出具体替代方案并说明得失）；
   - 有无**可补充的点**（遗漏的场景、边界、文档缺口）。
   - 数学公式和设计目的是否一致
     必须尊重本仓库事实：`AGENT.md` 的硬规则与架构不变式（English only in `Source/`、不跑构建、tabs/Allman、`WEAPONANIM_DEBUG` 门控、默认值单一归属、文档需同步等）。

2. **tech-reviewer（技术方案）** —— 读 `Docs/Tech/WeaponAnimator技术方案.md` 的改动：
   
   - 技术方案是否**支撑设计文档要求的表现**（逐项对照，包括公式、符号、坐标系、边界情况）；
   - 推导/公式/数值验算是否正确（有 `Docs/Tech` §5.4 的手算项就逐条核）；
   - 方案是否**可落地**（按它写的改动能实现吗），有没有循环依赖或实现不了的地方；
   - **设计文档与技术文档是否一致**（`AGENT.md` 硬规则 7：架构不变式移动时两份文档必须同一条改动里更新）；
   - 技术方案有没有不必要的复杂度，或漏掉的实现约束（性能、GC/内存、编译期门控、API 契约）。

3. **code-reviewer（代码 + 技术方案落地）** —— 读 `Source/WeaponAnimPlugin/` 的改动：
   
   - 代码是否**实现了设计文档应有的表现**（对照设计语义/公式/边界，而不是只看它自洽）；
   - 代码是否**足够简洁**（有无冗余分支、重复逻辑、死代码、过度设计）；
   - **架构设计是否合理**（职责边界、依赖方向、数据流、扩展点）；
   - **性能**是否在可接受范围内（每帧 N×M 次求值、查表、求逆、内存分配/GC）；
   - **架构/代码哲学是否具有良好的一致性**（与 `AGENT.md` 不变式、命名规则、注释风格、tabs/Allman、`Source/` 只写英文、`WEAPONANIM_DEBUG` 门控、单一真相来源等一致）；
   - 代码与**技术方案文档是否对得上**（文档写的行为 == 代码实际行为）。
   - 数学算法和设计目的是否一致

reviewer brief 里都要写清：

- 它们**只做只读检查**，不改文件、不跑构建（`AGENT.md` 硬规则 2：构建交给用户）；
- **按证据过滤，不按严重度**：只报本次 diff 引起或使其可达的具体问题，必须带源码证明 / 复现步骤 / 推导 / 契约矛盾，不要泛泛而谈的"建议"；
- 每条 finding 标 **P0 / P1 / P2**，最后一行必须是 `Merge verdict: BLOCK`、`Merge verdict: OK` 或 `Merge verdict: OK with notes`（P0 阻断、P1 发布前修、P2 只报告）。

## 汇总与修复

reviewer 返回后，parent 汇总分类：

- **P0 阻断项**，或需要用户拍板的 scope / 产品 / 架构决策；
- **P1**：本轮就值得修的；
- **P2**：只报告、本轮不动；
- **忽略 / 延后**的 feedback，附一句理由。

**不要盲目照单全收**。如果 reviewer 抛出一个未获批的产品/范围/架构决策，先停下来问用户，再决定是否启动 fix worker。

有值得本轮修的修复时，启动**一个** async forked `worker`（不设硬 `toolBudget` / 紧的 `usageBudget`），只应用汇总后的修复：

- 保持已批准的范围；
- 改动若移动了架构不变式，**必须同步更新 `Docs/Design/WeaponAnimator.md` 和 `Docs/Tech/WeaponAnimator技术方案.md`**（`AGENT.md` 硬规则 7），必要时同步 `AGENT.md`；
- **不跑构建**，把构建/验证交给用户；
- 回报：改动文件、跑过的命令与退出码、验证证据、意外发现、未完成项。

fix worker 返回后，只有它做了实质改动或处理了非平凡 finding 才开下一轮；不要为可选润色、推测性改进或已延后的 finding 反复循环。定向复检只问三个问题：被点名的 finding 是否解决、这次修复的爆炸半径内有没有引入新缺陷、之前的 P1/P2 是否仍然成立；结尾给 fix verdict 和 merge verdict。

## 何时停

以下任意一条成立就停：

- reviewer 没有 P0 阻断项、也没有本轮值得做的 P1；
- 剩下的 feedback 是可选的、推测性的或有意延后的；
- reviewer 抛出了需要用户拍板的决定；
- 达到最大轮数上限。

## 收尾

parent 自己检查最终 diff，确认聚焦的验证（不跑构建：按 `Docs/Tech` §5.4 列出需要用户手算/在 PIE 里验证的项），然后总结：跑了几轮、应用了哪些修复、验证情况、剩余延后项、为什么停。

用户附加的 target / 实现请求 / 轮数上限 / review focus：

$@
