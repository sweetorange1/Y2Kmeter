# Phase 2：7 层纯 CPU 渲染、图鉴 v2 迁移与免费原创桌宠 2.0 闭环

> **状态**：待总经理终审拍板  
> **所属计划**：[overview.md](overview.md)（Y2KMeter v4.0.0 虚拟宠物与 Steam DLC）  
> **预估工作量**：5 人日（复杂度：高）  
> **前置依赖**：[phase-1.md](phase-1.md) 全部验收通过并合入。

---

## 一、阶段目标

1. **落地解耦的 7 层纯 CPU 渲染管线（`PetRenderer` + `PetVisualSnapshot`）**：
   - 将渲染逻辑与养成/计时逻辑彻底分离：输入冻结的 `PetVisualSnapshot`（帧索引、三频段响应包络值、朝向、皮肤外观代次、穿搭与地台/道具 ID），输出 `juce::SoftwareImageType` 像素与精确点击热区（光晕与外框不扩大点击热区、保持透明空隙最终 alpha=0）。
   - 严格实现 7 层绘制序：`地台 → 音频响应道具 → 背光/光环 → 主体 → 头饰 → 前景脉冲 → 原 HUD`。
   - 实现基于精确 RGB 语义色键的色板重染色（支持原色 / 预设色板 / 跟随 18 套皮肤动态同步），并按 `(packRev, actor, frame, facing, equipHash, paletteHash, appearanceGen)` 缓存静态主体+头饰合成帧（动态灯效独立绘制，活跃图集与缩略图缓存软上限 `16 MiB`）。
   - 保持与现有 `VirtuPetStage.h` 全部 18 套皮肤的 `Theme Exclusive` 舞台互斥且可无损切回。
2. **落地免费原创桌宠 2.0 资产与基础体验**：
   - 交付 100% 原创免费物种 **条码精灵（`core:actor:barcode`）**（24 帧 `rig40.v1` 图集）+ **原创通用孵化蛋** + 免费基础资产（2 头饰 / 1 光环 / 2 色板 / 1 地台 / 1 响应道具）。
   - 按真实经过时间重构音频响应包络（`bass/mid/high/rms` + `on/off/holdTicks/cooldownTicks` 滞回阈值，无频谱时安全回退 RMS/待机），修复旧路径把变帧率回调固定按 50 ms 推进的时钟漂移。
   - 新增 **3 枚免费本地像素印章**（开张 / 接拍 / 定装），兼容老存档补记与满级用户完成。
3. **重构 `VirtuPetDex` 与存档无损迁移（`virtupet_dex_v2.xml`）**：
   - 分离「名录」「当次拥有资格」「图鉴进度」三类状态；废弃写死的 5×4 网格，改为按包动态分页，绘制与点击共用可见 ID 表；按物种独立保存最高等级、累计陪伴（同物种多窗取最大值）、分项口味、最近搭配与印章。
   - 布局存档保留 `intimacySchemaVersion=2` 与旧 `roleName`，追加 `petLook(version=1, actorId, headId, auraId, paletteId, stageId, propId)`；分离**请求 ID** 与**实际显示 ID**，缺包代显时自动保存仅写请求 ID，重装后自动复原且绝不串档/污染进度。
   - 实现 `virtupet_dex.xml` → `virtupet_dex_v2.xml` 原子迁移（写临时文件→回读校验→替换，保留 v1 原件备份）。
4. **建立状态与迁移单测 `Y2Kmeter_pet_state_test`**，同步产出真实单位美术制作工时基线（供 Phase 3/5 排期校准）。

---

## 二、涉及文件范围

- **新增模块与单测**：
  - `source/ui/modules/pet/PetVisualSnapshot.h`
  - `source/ui/modules/pet/PetRenderer.h` / `PetRenderer.cpp`
  - `tests/pet_state_test.cpp`（注册为 `Y2Kmeter_pet_state_test`）
- **最小侵入改造的现有源码**：
  - `source/ui/modules/VirtuPetModule.h` / `VirtuPetModule.cpp`（对接 `PetPackLoader` 帧查询、`PetRenderer` 绘制与脏区、真实经过时间包络、`petLook` 读写、本命零食旧名哈希保留、3 枚印章触发、安全换宠）
  - `source/ui/modules/VirtuPetDex.h` / `VirtuPetDex.cpp`（动态分页图鉴、名录/进度分离、`virtupet_dex_v2.xml` 原子读写与 v1 迁移）
  - `source/ui/ModuleWorkspace.cpp`（仅补齐 `petLook` 子树透传，保留旧属性兼容读）
- **资产与翻译**：
  - `assets/pet/core/`（条码精灵 24 帧图集、通用蛋、免费基础头饰/光环/色板/地台/道具、`loc/*.json`）
  - `i18n/{zh-CN,zh-TW,ja-JP,ko-KR,es-ES,pt-BR,ru-RU}.lang`（同步本阶段新增图鉴分页/印章 UI 键）
  - `CMakeLists.txt`（加入新增 `.cpp` 与 `Y2Kmeter_pet_state_test`）

---

## 三、本阶段明确不做什么

- **不**修改 `WelcomePanel.cpp` / `OnboardingFlow.cpp` 或衣橱独立弹窗（留待 Phase 3）。
- **不**制作任何付费 DLC 场景资产或接入 Steam Overlay / `isDlcInstalled` 真实判定（留待 Phase 3 / Phase 4）。
- **不**修改 `OfflineVideoExporter.cpp` 或分享卡/创意工坊逻辑（留待 Phase 4）。
- **不**重写 `VirtuPetModule` 跨屏物理与拖拽状态机，不改动 `ModuleType` 枚举序号。
- **不**允许任何 Direct2D 图像分配或 `Image::rescaled` 非整数倍缩放。

---

## 四、验收命令与通过标准

```powershell
# 1. 校验免费原创核心包像素与多语言完整性
py -3 scripts/lint_pet_pack.py --catalog assets/pet/catalog.json --pack assets/pet/core --contact-sheet build-noodle/core_contact_sheet.png

# 2. 编译相关测试与 Standalone
cmake -S . -B build-noodle -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF -DY2K_STEAM_BUILD=OFF
cmake --build build-noodle --target Y2Kmeter_pet_pack_test Y2Kmeter_pet_state_test Y2Kmeter_desktop_resident_p02_test Y2Kmeter_achievement_paths_test Y2Kmeter_Standalone -j 8

# 3. 执行状态迁移、驻留与成就回归单测
$env:Y2KM_TEST_MODE = '1'
$env:Y2KM_DISABLE_OS_AUTOSTART = '1'
ctest --test-dir build-noodle --output-on-failure --no-tests=error -R '^Y2Kmeter_(pet_pack|pet_state|desktop_resident_p02|achievement_paths)_test$'
```

**通过标准**：
1. `Y2Kmeter_pet_state_test` 全绿：覆盖旧亲密度曲线、v1→v2 连续两次迁移幂等、缺包代显→自动保存→重装恢复原请求 ID、同物种多窗陪伴取最大值、坏档回滚不清空、替身计数器验证只读模式零磁盘写入/零图鉴合并/零成就触发。
2. 人工检查 `core_contact_sheet.png`（1× 与 4×）：条码精灵 24 帧 × 左右镜像 × 免费穿搭零糊边、零锚点偏移；在全 18 套皮肤与 `Theme Exclusive` 切换下无残影、无崩溃。
3. 核查 7 份 `.lang` 文件 UTF-8 编码正确、无缺键无重复键；确认原 19 条 Steam 成就触发路径零回归。
