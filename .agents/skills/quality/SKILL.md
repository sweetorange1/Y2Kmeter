---
name: quality
description: Y2KMeter 交叉质量审查门禁。检查 diff、7 语 i18n、Steam/DLC 隔离、单测与快速门禁脚本，输出中文 stage_message 验收结论。
schedule: "紧跟 execute 之后的交叉评审阶段：由 Antigravity（claude 桥接槽位）审查 Codex 的提交产出。"
---

# 质量审查（Y2KMeter 交叉门禁）

全自动审查前一 `execute` 阶段在当前 worktree 中的代码变更。**审查报告与 `stage_message` 结论必须全部使用简体中文。**

## 审查清单

1. **变更范围核对**：运行 `git log -n 3 --oneline` 与 `git diff HEAD~1 --stat`，确认无越界修改、无临时编译产物入库、无泄露任何凭据/密钥。
2. **Y2KMeter 专属红线核对**：
   - **Steam / DLC 隔离**：检查改动中是否有人在共享代码里违规 `#include` Steamworks 头文件，或未做非 Steam / VST3 降级保护；
   - **7 语 `i18n` 完整性**：凡新增 UI 文案键，确认 7 份语言文件键齐备、UTF-8 编码、无商业禁词（免费开源口径除外）；
   - **`ModuleType` / 存档兼容**：确认未重排枚举、旧存档加载不丢数据；
   - **离线导出与测试模式兼容**：若改动 `VirtuPet`，确认不破坏 `OfflineVideoExporter` 与 `Y2KM_TEST_MODE=1` 内存隔离；
   - **纯 CPU 解码与视觉规范**：确认无隐式 Direct2D 图像分配、无违背 Y2K/硬边像素风格的大厂圆角渐变。
3. **自动化校验**：
   - 若存在 `build-noodle`，运行 `ctest --test-dir build-noodle --output-on-failure`；
   - 如有公司侧快速门禁可用，可运行相关静态/i18n 检查脚本（例如 `py -3 I:\艾萨克百货大楼公司\pipeline\y2kmeter_autotest\gate_l0_static_audit.py`）确认无新增高危违规。

## 输出验收结论（Verdict）

使用 `$NOODLE_SESSION_ID` 发送 `stage_message` 事件：

- **通过**：
  ```sh
  noodle event emit --session "$NOODLE_SESSION_ID" stage_message --payload '{"message":"代码范围干净，单测与 Y2KMeter 红线（Steam隔离/7语i18n/兼容）均核验通过，同意进入人工审核队列。","blocking":false}'
  ```
- **驳回**：
  ```sh
  noodle event emit --session "$NOODLE_SESSION_ID" stage_message --payload '{"message":"驳回：<写明具体文件路径、行号与需修复的问题>","blocking":true}'
  ```
