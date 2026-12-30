# Phase 4：Steam 4 态加载、P08 确定性导出与 P09 分享卡闭环

> **状态**：待总经理终审拍板  
> **所属计划**：[overview.md](overview.md)（Y2KMeter v4.0.0 虚拟宠物与 Steam DLC）  
> **预估工作量**：5 人日（复杂度：高）  
> **前置依赖**：[phase-3.md](phase-3.md) 全部验收通过并合入。

---

## 一、阶段目标

1. **打通 Steam 独立 DLC 4 态运行时加载与安全隔离**：
   - 仅经由 `source/steam/Y2KSteam.h` 运行期函数表获取 Steam 状态，在消息线程实现 4 态策略：
     1. **Steam 在线**：`available() && isDlcInstalled(newDlcAppId)` + `getAppInstallDir(4972120)` + `catalog.json` 清单摘要校验通过后挂载；已购缺文件显示“下载中或需校验”，绝不跨目录乱搜。
     2. **Steam 同安装根离线直启**：`backendLinked() && !available()` 时仅认本安装根（或 `.app` 旁）索引匹配且摘要有效的包，不唤起 Steam；后端恢复后重新在线核验。
     3. **官网非 Steam 版 / VST3 / AU**：只读免费包，禁扫全盘 Steam 库，禁弹商店；遇到 DAW 旧工程付费 ID 时静默代显并完整保留原请求 ID。
     4. **测试与导出模式**：仅在测试模式或显式注入时接收临时目录与假后端。
   - 在衣橱扩展详情按钮接入 `y2k::steam::activateOverlayToWebPage(...)`（使用 `catalog.json` 锁定的固定 AppID 商店地址，禁止包内自报外链；Overlay 不可用时展示可复制链接，不自动拉起系统浏览器）。
   - 在首次使用、打开衣橱、手动刷新与启动离线导出前触发轻量重验。
2. **改造 `VirtuPetModule` 构造前只读执行模式，打通 P08 确定性视频导出**：
   - 在构造 `VirtuPetModule` 之前区分「实时模式（持有进度写入器）」与「只读模式（预览/导出，无 Timer、无采集、无媒体订阅、无原生浮窗、无磁盘/图鉴/成就副作用）」，彻底堵死先恢复后开启离线钟导致的写脏漏洞。
   - 扩展 `FloatingModuleSnapshot` 携带宠物视觉白名单快照（冻结包版本、外观 ID、相对位置、朝向、动画相位、固定种子与进程内素材引用，按模块 ID 去重）；先按脚点和安全边距适配横/竖屏，导出中途卸载 DLC 不换脸。
   - 保证同输入、同种子、同平台连续导出两次的宠物区域逐帧 RGBA 完全一致；遵循 `Mp4VideoEncoder.h` 硬约束（4K 限 60 fps / 低分辨率支持 120 fps）。
3. **打通 P09 分享卡独立浮窗合成与隐私/防泄露负例保护**：
   - 在 `PluginEditor.cpp` 的 P09 分享卡首抓与刷新链路中，支持将用户选中的可见浮宠单次像素合成进分享卡（已有嵌入宠像素绝不重复叠加；默认屏蔽聊天气泡、曲名与系统桌面；支持开关关闭）。
   - 保持 `DeskShortCode` 与 `Y2KPresetPackage` 现有脱敏隔离契约，补充负例自动化测试：确认导出包/短码零付费 PNG、零清单、零本地路径、零曲名、零 `virtupet_dex` 个人档案。
4. **第 18 天 Go/No-Go 里程碑评审**：验证在线/离线/缺包/重装/卸载/导出全链路无阻断后，放行 Phase 5 量产。

---

## 二、涉及文件范围

- **改造的现有源码**：
  - `source/ui/modules/pet/PetCatalog.cpp` / `PetPackLoader.cpp`（接入 4 态宿主注入与刷新重验）
  - `source/ui/modules/pet/PetWardrobe.cpp`（接入锁定商店 URL 的 Overlay 跳转与复制回退、已安装/下载中/未安装提示态）
  - `source/ui/modules/VirtuPetModule.h` / `VirtuPetModule.cpp`（构造前只读执行模式、冻结视觉快照导入导出、确定性固定种子步进）
  - `source/export/OfflineVideoExporter.h` / `OfflineVideoExporter.cpp`（冻结宠物视觉快照、按脚点安全边距适配竖屏、零图鉴读写）
  - `PluginEditor.cpp` / `source/ui/ModulePanel.cpp`（P08 浮宠快照抓取、P09 分享卡单次合成与刷新、Steam 宿主状态注入）
  - `source/steam/Y2KSteam.h` / `Y2KSteam.cpp` / `Y2KSteamSteamworks.cpp`（仅按需补齐无副作用状态查询，严守运行期注册模式）
- **单测扩充**：
  - `tests/video_export_p08_test.cpp`（保留官方预设无宠契约，新增含宠确定性双跑 RGBA 逐帧对比、4K120 自动降 60、无频谱与取消重试用例）
  - `tests/share_card_p09_test.cpp`（新增浮宠单次合成、嵌入不重叠、隐私脱敏用例）
  - `tests/workshop_test.cpp` / `tests/shortcode_workshop_test.cpp`（新增防 DLC 原图/清单/图鉴/曲名泄露负例）
  - `tests/pet_pack_test.cpp`（补齐在线/离线/非 Steam/卸载重装 4 态假后端矩阵）

---

## 三、本阶段明确不做什么

- **不**修改 `Y2Kmeter_installer.iss` 或正式发布 SteamPipe 线上 Depot（留待 Phase 5）。
- **不**把虚拟宠物整树开放进旧版短码或 Steam 创意工坊预设包（维持首发脱敏边界）。
- **不**让 VST3 / AU 在本阶段扫描本地 Steam 库或链接任何 Steamworks 符号。
- **不**启动第 2、第 3 套美术量产（须以本阶段第 18 天 Go/No-Go 门禁为前提）。

---

## 四、验收命令与通过标准

```powershell
# 1. 非 Steam 构建 + 完整导出/分享/工坊/包测试矩阵
cmake -S . -B build-noodle -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF -DY2K_STEAM_BUILD=OFF
cmake --build build-noodle --target Y2Kmeter_pet_pack_test Y2Kmeter_pet_state_test Y2Kmeter_video_export_p08_test Y2Kmeter_share_card_p09_test Y2Kmeter_workshop_test Y2Kmeter_shortcode_workshop_test Y2Kmeter_Standalone -j 8

$env:Y2KM_TEST_MODE = '1'
$env:Y2KM_DISABLE_OS_AUTOSTART = '1'
ctest --test-dir build-noodle --output-on-failure --no-tests=error -R '^Y2Kmeter_(pet_pack|pet_state|video_export_p08|share_card_p09|workshop|shortcode_workshop)_test$'

# 2. 独立 Steam 构建目录交叉核验（确认共享库/插件零 Steam 泄漏、Steam Standalone 正常编译）
cmake -S . -B build-noodle-steam -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF -DY2K_STEAM_BUILD=ON
cmake --build build-noodle-steam --target Y2Kmeter_Standalone -j 8
```

**通过标准（第 18 天 Go/No-Go 门禁）**：
1. 上述 6 套 CTest 全部通过：P08 双次导出逐帧宠物 RGBA 差异为 0 且真实图鉴写入计数为 0；工坊与短码负例检测零付费资产与隐私字段泄露。
2. 检查非 Steam 构建产物导入表（`dumpbin /dependents`）：`Y2Kmeter.exe` 与插件目标**零 `steam_api64.dll` 依赖**；Steam 构建产物仅 `Y2Kmeter_Standalone` 含 Steam 依赖。
3. 使用测试包完成「在线加载 → 离线直启 → 缺包代显 → 重装复原 → 卸载清理」全流程演练零崩溃、零丢档。
4. **取舍兜底**：若 P09 分享卡在极端 DPI/嵌入场景出现难以快速收口的回归，允许 P09 含宠合成延后并撤回对应宣传，但 **P08 离线导出与存档迁移绝不允许带病放行**。
