---
name: schedule
description: Y2KMeter v4.0.0 工单调度器。读取 .noodle/mise.json 与 brain/plans/，写出 .noodle/orders-next.json，支持「双 AI 联合方案研讨」与「C++/JUCE 编码开发」两类流水线。
schedule: "当工单为空、待办清单变更，或前序工单完成需要推进下一阶段时触发。"
---

# 排期调度（Y2KMeter v4.0.0）

读取 `.noodle/mise.json`，写出 `.noodle/orders-next.json`。
禁止直接写 `.noodle/orders.json` —— 由 Noodle 自动原子提升。
所有工单标题（`title`）、调度理由（`rationale`）、阶段提示词（`prompt`）与总结**必须全部使用简体中文**。

## 模型与双智能体路由策略（严格执行）

- **Antigravity CLI (`agy`)**：固定 `with: "claude"`，`model: "gemini-4-neon-xhigh"`（负责 `schedule` 调度、`propose` 首轮提案、`synthesize` 终案收敛、`quality` 交叉审查）。
- **Codex CLI**：固定 `with: "codex"`，`model: "gpt-6.3-astra"`（已在 `.noodle.toml` 配置 Max 推理且关闭 fast 省 token；负责 `critique` 红队拷打与 `execute` C++/JUCE 编码实现）。

## 调度规则

1. **串行单工单铁律**：若 `active_summary.total > 0`，立即写出 `{"orders": []}` 并退出，严禁并行派发第二个工单。
2. 选取 `backlog` 中第一条 `status == "open"` 且未在 `recent_history` 中完成或正在执行的待办项。
3. **根据待办标签选择对应流水线**：
   - **情况 A：联合方案研讨任务**（标签含 `discuss` 或 `plan`，或标题明确要求联合讨论方案）：
     - 先检查 `brain/plans/01-v4-virtupet-dlc/round-1-antigravity.md` 是否已存在：
       - 若**已存在**（首轮提案已完成并合入），**不要重复跑 `propose`**，直接生成 **2 阶段串行讨论工单**：
         - 阶段 0：`do: "critique"`，`with: "codex"`，`model: "gpt-6.3-astra"`，`runtime: "process"`，`group: 0`
         - 阶段 1：`do: "synthesize"`，`with: "claude"`，`model: "gemini-4-neon-xhigh"`，`runtime: "process"`，`group: 1`
       - 若**尚不存在**，生成完整 **3 阶段串行讨论工单**（`propose` → `critique` → `synthesize`）。
   - **情况 B：常规开发施工任务**（代码实现任务）：
     生成 **2 阶段串行施工工单**：
     - 阶段 0：`do: "execute"`，`with: "codex"`，`model: "gpt-6.3-astra"`，`runtime: "process"`，`group: 0`
     - 阶段 1：`do: "quality"`，`with: "claude"`，`model: "gemini-4-neon-xhigh"`，`runtime: "process"`，`group: 1`
4. 阶段对象内**不要**填写 `status` 或 `skill` 字段（Noodle 自动补齐）。
5. 待办为空时直接写出 `{"orders": []}` 并退出。
