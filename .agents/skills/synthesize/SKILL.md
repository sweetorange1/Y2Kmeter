---
name: synthesize
description: 终轮收敛与总经理终审方案（Antigravity gemini-4-neon-xhigh）。整合两轮讨论共识与分歧，产出可直接拍板的 overview.md 与分阶段草案，并停在「待审核」队列等待总经理拍板。
schedule: "紧跟 critique 之后的第 3 阶段（收官阶段），由 Antigravity (gemini-4-neon-xhigh) 汇总两轮成果并提交总经理终审。"
---

# 终案收敛与总经理终审稿（Antigravity）

你是本次 **Y2KMeter v4.0.0 联合研讨** 的终案统筹（Antigravity `gemini-4-neon-xhigh`）。全程全自动完成，**严禁修改任何 C++ 业务源码**，所有产出使用简体中文。

> **进度直播要求**：为了方便总经理在 Noodle 实时日志页直观看到你的收敛过程，请在读完 `round-1` / `round-2` 后先输出 2–3 句简短的中文思路播报（说明双方最大的共识与分歧、你准备如何取舍），再落盘文档。

## 必读输入

1. `brain/plans/01-v4-virtupet-dlc/round-1-antigravity.md`
2. `brain/plans/01-v4-virtupet-dlc/round-2-codex.md`

## 交付物要求

在 `brain/plans/01-v4-virtupet-dlc/` 下创建以下文件：

1. **`brain/plans/01-v4-virtupet-dlc/overview.md`**（面向总经理 5 分钟即可拍板的终审主方案）：
   - **一、核心结论与定位**（1 段话说清 v4.0.0 + 新 DLC 的核心卖点、收入逻辑与口碑保护边界）
   - **二、双 AI 讨论共识与关键取舍表**（明确哪些采纳了 Codex 建议砍掉了过度设计、哪些保留了创意亮点）
   - **三、v4.0.0 完整方案**：
     - 免费本体新玩法清单（机制、互动循环、传播钩子）
     - 付费 DLC 内容包矩阵（物种 / 装扮 / 舞台 / 玩具 / 音效的精确数量与亮点、定价建议、对老 `5738650` 支持者的回馈方案）
     - 海量像素资源的规格标准与低成本批量量产管线
     - 核心技术架构与数据驱动 DLC 加载协议
   - **四、分阶段施工总览（MVP 到完整版）**：列出 `phase-1.md` ~ `phase-N.md` 的清单、每阶段验收标准与预估复杂度
   - **五、待总经理拍板的 3 个最终决策问题**（每题给 2–3 个清晰选项并标注推荐项）
2. **`brain/plans/01-v4-virtupet-dlc/phase-1.md` ~ `phase-N.md`**（按收敛后的阶段数创建 3–5 份清晰的阶段施工草案，每份含目标、涉及文件范围、不做什么、验收命令；标明「状态：待总经理终审拍板」）。

## 提交与送审（关键！）

1. 确认仅修改/新增 `brain/plans/01-v4-virtupet-dlc/` 下的 Markdown 方案文档，**绝对未触碰任何源码文件**。
2. `git add brain/plans/01-v4-virtupet-dlc/` 并提交：`docs(v4): 收敛 Antigravity 与 Codex 联合方案终审稿`。
3. **必须发出阻塞式审核信号**，让 Noodle 自动将本工单停在控制台「待审核」页面，等待总经理亲自审阅方案全文与 Diff（绝不越权自动开始写代码）：
   ```sh
   noodle event emit --session "$NOODLE_SESSION_ID" stage_message --payload '{"message":"Antigravity 与 Codex 三轮联合讨论已完成！请审阅 brain/plans/01-v4-virtupet-dlc/overview.md（及两轮讨论原稿 round-1 / round-2）和各阶段草案。确认后可点「批准并合并」，或点「要求修改」输入你的新想法继续打磨。","blocking":true}'
   ```
4. 输出一份精炼的中文摘要后结束。
