# Spec 跨模型协作协议（SPEC_PROTOCOL）

本协议用于规范 `mooncake-ui` 在**多模型、跨对话、冷启动**场景下的 Spec-Driven 协作，确保任何新开启的架构/审查 Agent 或编码 Agent 都能在零聊天上下文的情况下无缝衔接。

## 1. 角色定义与权限边界（模型无关）

协作按**角色**划分，不绑定具体模型，随时可替换或进一步细分：

| 角色 | 核心职责 | 允许修改范围 | 明确禁止 |
| :--- | :--- | :--- | :--- |
| **Human Owner** | 定产品与技术方向、跨对话传递上下文、最终拍板与发版 | 全部 | — |
| **Architect / Reviewer** | 维护架构演进、编写与修订 Spec、裁决技术分歧、执行阶段性代码审查与验收 | `docs/`、`AGENTS.md`、规范配置（除非 Owner 显式要求，否则不直接替 Implementer 写业务源码） | 口头验收（必须跑真实构建/测试并核对代码） |
| **Implementer** | 严格按 `Ready` 状态的 Spec 实现代码、单元测试、示例并完成自检 | `CMakeLists.txt`、`CMakePresets.json`、`include/`、`src/`、`backends/`、`examples/`、`tests/`、`tools/` | 擅自修改 `docs/ARCHITECTURE.md`、`AGENTS.md` 或已冻结的 `docs/specs/*.md` |

## 2. 唯一事实来源与“零聊天记忆”原则

* **优先级**：`AGENTS.md`（全局硬红线） > `docs/specs/NN-<name>.md`（当前阶段精确契约） > `docs/ARCHITECTURE.md`（全局架构蓝图） > 已验收的现有代码库。
* **零聊天记忆假设**：严禁依赖“上一轮对话里讨论过”的口头共识。任何经确认的接口变更、边界妥协或新增约束，必须由 Architect 写入对应 Spec 的 `变更日志` 后才算生效。

## 3. Spec 生命周期状态机

每份 `docs/specs/NN-<module>.md` 头部必须标注以下状态之一：

1. **`Draft`**：起草与讨论中，禁止编码开工。
2. **`Ready`**：接口、不变量与验收项已冻结，可冷启动 Implementer 开工。
3. **`In Progress`**：编码实现中。
4. **`In Review`**：Implementer 已提交交付报告，等待 Architect 验收。
5. **`Changes Requested`**：验收未通过，附带分级问题清单退回 Implementer 修复。
6. **`Accepted`**：验收通过并成为基线；归档至 `docs/specs/archive/`（`docs/specs/` 根目录仅保留当前活跃 Spec），并同步刷新 `docs/ARCHITECTURE.md` 现行基线描述。后续如需改公开接口，必须新开 Spec。

## 4. Architect 输出 Spec 的强制格式

Architect 起草或更新任何 `docs/specs/NN-<name>.md` 时，必须按以下 7 节对齐输出，避免编码 Agent 猜测：

1. **元信息头**：Spec 编号、状态、所属 Phase、前置阅读、依赖的已验收 Spec。
2. **范围与非目标（Scope & Non-Goals）**：明确做什么、明确本阶段不做什么，防止范围蔓延。
3. **目录与文件清单**：明确新增/修改的精确路径。
4. **公开 API、数据结构与核心不变量**：给出精确 C++20 签名、所有权/内存/对齐/线程约束。
5. **边界条件与错误处理**：无异常（`-fno-exceptions`）下的失败返回值、容量上限与防御行为。
6. **可执行验收标准（Acceptance Criteria）**：精确编译预设、单测用例要求、无头诊断/像素指标、零注释与单向依赖检查项。
7. **变更日志（Changelog）**：记录 Spec 冻结后的所有修订日期与原因。

## 5. Implementer 冷启动与交付契约

### 5.1 冷启动必读顺序
1. `AGENTS.md`（全局硬红线：Google C++20、非 `examples/` 极简不变量注释、L1/L2 热路径零隐式堆分配与 L3 效果/易用优先且严禁大栈数组、MIT 协议）
2. `docs/SPEC_PROTOCOL.md`（本协作协议）
3. 当前任务目标 `docs/specs/NN-<name>.md`
4. 相关既有头文件与构建配置

### 5.2 歧义与阻塞熔断规则（Blocker Protocol）
若发现 Spec 存在歧义、缺失定义、与既有代码冲突或无法在不破坏红线的前提下实现：
* **立即停止猜测与擅自造 API**。
* 输出结构化阻塞说明交回 Architect 裁决：
  ```text
  [SPEC_BLOCKER]
  - Spec & Section: docs/specs/NN-xxx.md §X.Y
  - Issue: 一句话描述冲突或歧义
  - Options:
    1) 方案 A（优点 / 代价）
    2) 方案 B（优点 / 代价）
  - Recommendation: 推荐方案及理由
  ```

### 5.3 交付报告固定模板（Implementer Handoff）
完成编码与自检后，Implementer 必须输出以下格式报告（便于 Owner 直接转交 Architect 验收）：

```text
[HANDOFF]
- Spec: docs/specs/NN-xxx.md
- Status: Ready for Review
- Files Changed: <新增/修改文件列表>
- Spec Deviations: None（若有偏离必须逐条列出原因）
- Verification:
  - Build: <命令 + 是否零警告>
  - Unit Tests: <命令 + 通过数/总数>
  - Headless / Example: <命令 + 关键输出指标>
  - Zero-Comment Check: <非 examples/ 目录注释检查结果>
- Notes / Follow-ups: <已知局限或下阶段关注点，无则填 None>
```

## 6. Architect 验收与 Review 输出契约

Architect 验收必须基于**真实读取源码 + 实测构建与测试输出**，并给出明确裁决：

* **Verdict**：`ACCEPTED` 或 `CHANGES_REQUESTED`。
* **问题分级**：
  * **`[P0-Blocker]`**：违反 Spec 公开 API/不变量、破坏三层单向依赖、违反非 `examples/` 零注释或热路径零堆分配或 MIT 协议红线、编译警告或单测失败（**必须修复**）。
  * **`[P1-Major]`**：边界条件遗漏、内存/越界隐患、测试覆盖缺失、模块职责混乱（**需修复**）。
  * **`[P2-Nit]`**：局部命名或代码整洁度建议（**不阻塞验收**）。
* **验收输出模板**：
  ```text
  [REVIEW_VERDICT]
  - Spec: docs/specs/NN-xxx.md
  - Verdict: ACCEPTED | CHANGES_REQUESTED
  - Checks Run: <实际执行的构建/测试/零注释/依赖检查命令>
  - Findings:
    - [P0/P1/P2] <file:line> — <问题描述与期望修复方向>
  - Next Step: <进入下一阶段 Spec / 修复 P0-P1 后重交>
  ```

## 7. 跨对话即拷即用冷启动 Prompt 模板

### 给 Implementer 开工
```text
请先依次阅读 AGENTS.md、docs/SPEC_PROTOCOL.md 和 docs/specs/01-l1-render-core.md。
严格按协议与 Spec 实现 Phase 1，遵守 Google C++20 与非 examples/ 零注释规范。
如遇 Spec 歧义按 [SPEC_BLOCKER] 格式上报；完成后跑通全部构建与自检并按 [HANDOFF] 格式交付。
```

### 给 Implementer 修复 Review 问题
```text
请先阅读 AGENTS.md、docs/SPEC_PROTOCOL.md、docs/specs/01-l1-render-core.md 及下方 [REVIEW_VERDICT]。
修复其中全部 P0/P1 问题，重新跑通构建、单测与零注释检查，并按 [HANDOFF] 格式回复。
```

### 给 Architect 执行验收
```text
请按 docs/SPEC_PROTOCOL.md 和 docs/specs/01-l1-render-core.md 对当前仓库实现执行阶段性验收，
实测构建、单测、示例与零注释/依赖红线，并按 [REVIEW_VERDICT] 格式输出结论。
```
