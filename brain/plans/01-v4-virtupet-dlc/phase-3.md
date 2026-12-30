# Phase 3：衣橱试穿、首启 30 秒体验与样板套装「地下唱片店」

> **状态**：待总经理终审拍板  
> **所属计划**：[overview.md](overview.md)（Y2KMeter v4.0.0 虚拟宠物与 Steam DLC）  
> **预估工作量**：5 人日（复杂度：高）  
> **前置依赖**：[phase-2.md](phase-2.md) 全部验收通过并合入。

---

## 一、阶段目标

1. **交付衣橱与场景装扮面板（`PetWardrobe`）**：
   - 全量复用 `VirtuPetDex.h` 的 `y2k::petui` 异形壳体与安全边距（天然适配 18 套皮肤），支持：
     - **一键套装应用**与**单件拆搭**（物种 / 头饰 / 光环 / 色板 / 地台 / 音频响应道具）；
     - **3 个本机搭配存档位** + **试穿前快照与一键撤销回滚**；
     - **听歌口味智能推搭**（累计伴听 ≥180 秒后按现有 `MusicTastePersona` 展示温和推荐条，用户确认才可逆应用）；
     - **非入侵式扩展预览**：未装 DLC 时在衣橱内可查看标注样片（免费件实时换装、付费件看明确标注的样片或已安装真件），关闭试穿立即无损回滚。
2. **打通首启 0–30 秒无侵入体验并修复既有浮窗分歧 Bug**：
   - 改造 `WelcomePanel.cpp` 声音配置页：在电平表旁绘制只读免费条码精灵（直接读取现有左右电平，静音标注「动作演示」，绝不造假电平、不切音源、不写盘）；支持同页试戴免费耳机、点击「领养到当前桌面」召回或领养；无声时提供回声音设置入口但不阻塞跳过。
   - **修复既有浮窗分歧**：统一 `PluginEditor.cpp` / `ModuleWorkspace.cpp` / `OnboardingFlow.cpp` 中浮窗与画布的模块 ID 查找（解决领养能找浮窗但聚光/下一步/自动推进只查画布的历史问题），支持跨窗屏幕坐标聚光或指向提示；确保默认专业仪表布局（`horizontalFull` / `defaultGrid`）零改动、仅在明确选整套引导布局时才重排工作区。
3. **完成第 1 套 DLC 样板套装「地下唱片店」并跑通体验验证门禁**：
   - 在隔离测试目录交付第 1 套完整样板包（**卡带小魔** 24 帧图集 + 2 头饰 + 1 光环 + 2 色板 + 唱片店地台 + 低音振膜音箱道具 + 套装预设 + 演示样片）。
   - 精确统计第 1 套从母帧到接触表签收的**实际人工耗时**（作为 Phase 5 是否如期扩产其余 2 套的硬依据）。
   - 录制 10 秒静音无声对照实录并执行小样盲测（10 名新用户 + 5 名专业仪表老用户）。

---

## 二、涉及文件范围

- **新增模块与测试样板**：
  - `source/ui/modules/pet/PetWardrobe.h` / `PetWardrobe.cpp`
  - 隔离测试样板包（位于外部测试路径或受控 `tests/fixtures/`，**严禁混入公共免费安装包暂存区**）
- **改造的现有源码**：
  - `source/ui/WelcomePanel.cpp` / `WelcomePanel.h`（声音页只读宠物预览与自愿领养按钮）
  - `source/ui/OnboardingFlow.cpp`（统一目标模块 ID 追踪与跨窗聚光降级提示）
  - `PluginEditor.cpp` / `source/ui/ModuleWorkspace.cpp`（统一画布+浮窗查找、右键添加 ID 记忆、老用户宠物菜单直开衣橱）
  - `source/ui/modules/VirtuPetModule.cpp`（挂接衣橱打开入口与试穿回滚回调）
- **翻译与单测**：
  - `i18n/{zh-CN,zh-TW,ja-JP,ko-KR,es-ES,pt-BR,ru-RU}.lang`（补齐衣橱、试穿、推荐与声音页预览文案）
  - `tests/onboarding_test.cpp`（新增连点防重、右键添加后点下一步、托盘恢复、多宠共存、跨窗聚光、声音页只读不写盘用例）
  - `CMakeLists.txt`（加入 `PetWardrobe.cpp`）

---

## 三、本阶段明确不做什么

- **不**生产第 2、第 3 套付费 DLC 场景（必须等本阶段盲测通过且实测单位工时可控，才在 Phase 5 放行）。
- **不**改动 `OfflineVideoExporter.cpp`、P09 分享卡或短码/创意工坊模块（留待 Phase 4）。
- **不**接入真实 Steam `ISteamApps` 联网流程或发布 SteamPipe Depot（留待 Phase 4 / Phase 5）。
- **不**向老用户强制重放新手引导，**不**在 DAW/插件或后台弹出任何商业提示。

---

## 四、验收命令与通过标准

```powershell
# 1. 样板包像素与接触表校验
py -3 scripts/lint_pet_pack.py --pack <stage_club01_sample_dir> --contact-sheet build-noodle/club01_sample_contact_sheet.png

# 2. 编译并运行首启、P11、包与状态测试集
cmake -S . -B build-noodle -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF -DY2K_STEAM_BUILD=OFF
cmake --build build-noodle --target Y2Kmeter_onboarding_test Y2Kmeter_full_v37_p11_test Y2Kmeter_pet_pack_test Y2Kmeter_pet_state_test Y2Kmeter_Standalone -j 8

$env:Y2KM_TEST_MODE = '1'
$env:Y2KM_DISABLE_OS_AUTOSTART = '1'
ctest --test-dir build-noodle --output-on-failure --no-tests=error -R '^Y2Kmeter_(onboarding|full_v37_p11|pet_pack|pet_state)_test$'
```

**通过标准（第 13 天体验与产能双门禁）**：
1. 全部自动化测试通过，无重复领养、无误重排默认专业仪表布局、关闭试穿 100% 回滚。
2. 18 套皮肤 × 8 语言巡检 `PetWardrobe` 弹窗无文字截断、无圆角切边泄露。
3. **小样验证门槛**：10 名首次体验者 ≥8 人无口头提示在 30 秒内看到音乐联动反应、≥6 人能说清「免费底座 vs 唱片店套装」差异；5 名老仪表用户 0 次非自愿改布局或切音源。
4. **产能门禁**：记录第 1 套完整实际人时；若单套含修帧超过 2 人日，立即优化像素脚本/骨架并在评审会上重新评估 Phase 5 排期，绝不盲目铺产。
