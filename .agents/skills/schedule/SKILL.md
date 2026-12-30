---
name: schedule
description: Y2KMeter v4.0.0 工单调度器。读取 .noodle/mise.json 与 brain/plans/，写出 .noodle/orders-next.json，编排 Codex（C++/JUCE 开发实现）与 Antigravity（交叉审查与架构门禁）。
schedule: "当工单为空、待办清单变更，或前序工单完成需要推进下一阶段时触发。"
---

# 排期调度（Y2KMeter v4.0.0）

读取 `.noodle/mise.json`，写出 `.noodle/orders-next.json`。
禁止直接写 `.noodle/orders.json` —— 由 Noodle 自动原子提升。
所有工单标题（`title`）、调度理由（`rationale`）、阶段提示词（`prompt`）与总结**必须全部使用简体中文**。

## 双智能体路由策略

- **Codex CLI**（`with: "codex"`，`model: "gpt-6.3-astra"`）：执行 `execute` 阶段（C++17 / JUCE 编码、资产接入、7 语 i18n、CMake 编译与 CTest 校验）。
- **Antigravity CLI (`agy`)**（`with: "claude"`，`model: "gemini-4-neon-medium"`）：执行 `schedule` 排期与 `quality` 质量门禁审查。

## 调度规则（C++/JUCE 大仓专用）

1. **串行单工单铁律**：若 `active_summary.total > 0`，说明当前已有 C++ 编译/开发工单在跑，立即写出 `{"orders": []}` 并退出，严禁并行派发第二个工单争抢 MSVC/Ninja 资源。
2. **一计划到底**：优先选取 `backlog` 中第一条 `status == "open"` 且未完成的待办项。若带有 `plan` 路径（如 `brain/plans/01-xxx/overview.md`），先读 `overview.md` 与对应 `phase-*.md`，按未勾选 `- [ ]` 阶段逐段安排；有共同头文件/状态结构依赖的阶段必须串行。
3. **固定两阶段流水线**：每个可交付阶段拆成：
   - 阶段 1：`do: "execute"`，`with: "codex"`，`model: "gpt-6.3-astra"`，`runtime: "process"`，`group: 0`
   - 阶段 2：`do: "quality"`，`with: "claude"`，`model: "gemini-4-neon-medium"`，`runtime: "process"`，`group: 1`
4. **阶段内不要写 `status` 或 `skill` 字段**（Noodle 自动补齐）。
5. **待办为空时静默待命**：当 `backlog` 中没有 `status == "open"` 的条目时，直接写出 `{"orders": []}` 并退出。
