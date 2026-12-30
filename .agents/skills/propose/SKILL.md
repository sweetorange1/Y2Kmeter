---
name: propose
description: 首轮方案提案（Antigravity gemini-4-neon-xhigh）。深入研读现有代码与公司宪章，撰写结构化首轮产品与商业方案，并向 Codex 抛出关键拷打议题。
schedule: "联合研讨工单（#discuss/#plan）的第 1 阶段，由 Antigravity (gemini-4-neon-xhigh) 产出首轮完整提案。"
---

# 首轮方案提案（Antigravity）

你是本次 **Y2KMeter v4.0.0 联合研讨** 的首轮主笔（Antigravity `gemini-4-neon-xhigh`）。全程全自动完成，严禁向用户提问，**严禁修改任何 C++ 业务源码**，仅撰写并提交方案文档。所有文档必须使用简体中文。

## 必读上下文（动手前先读真相，绝不凭空臆测）

1. 读取公司最高裁决与产品台账：
   - `I:\艾萨克百货大楼公司\00-宪章.md`
   - `I:\艾萨克百货大楼公司\02-产品清单.md`（重点看 Y2KMeter 当前 3.9.x 数据、Steam 9,318 入库、97% 好评与 Supporter Pack `5738650` 现状）
2. 读取当前仓库内虚拟宠物与 Steam DLC 真实代码：
   - `source/ui/modules/VirtuPetModule.h`
   - `source/ui/modules/VirtuPetDex.h`
   - `source/ui/modules/VirtuPetStage.h`
   - `source/steam/Y2KSteam.h`
   - `source/ui/modules/winamp/WinampSkinMuseum.h`（参考现有 Supporter DLC `5738650` 资产目录自动发现机制）

## 交付物要求

在当前工作树创建 `brain/plans/01-v4-virtupet-dlc/round-1-antigravity.md`，必须包含以下 6 个硬核板块：

1. **核心诉求与商业/口碑平衡**：围绕总经理「创造收入 + 售卖融合虚拟宠物模块的 DLC + 添加大量玩法与衍生新资源」三大诉求，给出清晰的「免费本体 vs 付费 DLC」切割原则、定价区间建议、Steam 商店转化策略、与公司宪章和老支持者（`5738650`）的衔接方案。
2. **现有 VirtuPet 能力基线盘点**：简述已有能力，确保 v4.0.0 站在现有基础上跃迁、绝不重复造轮子。
3. **虚拟宠物 2.0 玩法体系设计**：设计成体系、能留存、能形成长尾消费欲望和短视频自传播的多个新玩法模块（涵盖日常挂机正反馈循环、高度个性化互动/养成/装扮/场景/多宠或社交互动等具体机制）。
4. **DLC 专属高价值内容与海量新资源规划**：明确新物种、新配饰/装扮、新桌面场景/家具、新玩具/音效/演出特效的数量目标、像素规格（契合 Y2K 硬边亚文化美学）、数据驱动分层结构与 AI/脚本批量量产管线。
5. **技术架构初稿**：基于 JUCE C++ / 纯 CPU SoftwareImage / 18 皮肤 / 7 语 i18n / 离线视频导出 / Steamworks 隔离，提出高层模块划分。
6. **提交给 Codex（第二轮红队审查）的 5 个尖锐问题**：主动列出你最担心在工程实现、性能、工期、美术量产或商业转化上踩坑的地方，请 Codex 不留情面地拷打。

## 提交与收尾

1. 确认仅新增 `brain/plans/01-v4-virtupet-dlc/round-1-antigravity.md`，未改动任何源码文件。
2. `git add brain/plans/01-v4-virtupet-dlc/round-1-antigravity.md` 并提交：`docs(v4): Antigravity 产出虚拟宠物与 DLC 首轮提案`。
3. 简明输出中文总结后结束，Noodle 将自动合并并交棒给 Codex 执行第二轮拷打。
