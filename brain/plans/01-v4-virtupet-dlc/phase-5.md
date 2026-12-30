# Phase 5：三套首发 DLC 量产、7 语/18 皮肤验收与双平台发布候选

> **状态**：待总经理终审拍板  
> **所属计划**：[overview.md](overview.md)（Y2KMeter v4.0.0 虚拟宠物与 Steam DLC）  
> **预估工作量**：7 人日（4 日量产与修帧 + 3 日本地化/打包/实机终检）+ 5 缓冲日（复杂度：中-高）  
> **前置依赖**：[phase-4.md](phase-4.md) 通过第 18 天 Go/No-Go 门禁，且总经理已完成法务/清权/定价三项终审拍板。

---

## 一、阶段目标

1. **量产并签收完整首发 DLC《地下唱片街（`club01`）》三套场景与老包赠礼**：
   - 在 Phase 3 实测单位产能通过的前提下，补齐并逐帧签收另外 2 套原创主题场景：
     - **深夜显像室**：显像管幽灵（24 帧 `rig40.v1`）+ 2 头饰 + 1 光环 + 2 色板 + 显像室地台 + 波形监视器响应道具；
     - **千禧天台**：铬银飞蛾（24 帧 `rig40.v1`）+ 2 头饰 + 1 光环 + 2 色板 + 天台护栏地台 + 信号天线灯响应道具。
   - 更新本体 `assets/pet/catalog.json` 中的正式 DLC AppID、revision 与清单 SHA-256 摘要，以及 3 套场景的高清标注演示样片。
   - 若总经理拍板采纳决策 3 选项 A，同步产出老支持者包 `5738650` 的免费更新赠礼（「艾萨克初代 VIP 纪念配饰」），通过同一 `lint_pet_pack.py` 门禁验收。
   - 若清权结果触发“历史 20 只旧宠全退熔断预案”，在本阶段前/内补齐至 ≥4 只免费原创基础物种并经用户迁移验证，再行商业上架。
2. **8 语言全量本地化与 18 套皮肤矩阵视觉回归**：
   - 补齐主程序 7 份 `.lang` 文件（`zh-CN, zh-TW, ja-JP, ko-KR, es-ES, pt-BR, ru-RU`）与 DLC 包内 8 语 `loc/*.json` 全量文案，确保无缺键、无占位符错位、无 CJK 缺字、无窄窗截断与圆角切边。
   - 验证语言热切换、皮肤热切换后宠物穿搭与色板状态完好。
3. **双平台独立打包隔离与清权白名单校验**：
   - 确保 Windows 与 macOS 的本体暂存区、免费安装器与公共开源仓库**严格排除付费 DLC 原图**；新 DLC 走独立 SteamPipe Depot 映射（macOS 与已签名 `.app` 并列，绝不污染签名包内文件）。
   - 用同一份已核权白名单生成清洁免费资产包，校准 `build_steam.ps1`、`CMakeLists.txt`（macOS `.app`/VST3/AU 拷贝段）与 `scripts/verify_steam_macos.py` 发行清单核对（严守不破坏 `Y2Kmeter_installer.iss` 原渠道隔离规则）。
   - 同步升级版本号时严格遵守删除构建目录 `JuceLibraryCode/*_resources.rc` 后重新 configure 的规范。
4. **通过发售前最后三道实机终检门槛**：真实桌面多屏混合 DPI 与原生穿透、10 分钟同机性能跑分对照、全状态安装/卸载/回滚演练。

---

## 二、涉及文件范围

- **DLC 独立交付暂存目录（不入主仓库公开免费打包清单）**：
  - `<DLC_Staging>/PetPacks/club01/`（完整 3 物种、21 件资产、3 套 `looks.json`、8 语 `loc/*.json`、`pack_manifest.json`、`NOTICE.txt`）
  - `<Legacy_5738650_Update>/`（若拍板启用旧包原地赠礼）
- **本体目录索引、翻译与打包校验脚本**：
  - `assets/pet/catalog.json`（更新正式 `club01` 条目、SHA-256 白名单与标注预览样片）
  - `i18n/{zh-CN,zh-TW,ja-JP,ko-KR,es-ES,pt-BR,ru-RU}.lang`
  - `build_steam.ps1` / `scripts/verify_steam_macos.py` / `packaging/steam/`（仅限 Steam Depot 校验与独立 DLC 暂存映射；绝不把付费源图混入 `mac_preview.vdf` 或本体 `dist-steam/content/`）
  - `CMakeLists.txt`（仅在正式发版升 `4.0.0` 且白名单定稿后更新版本与清洁免费包列表）
- **商店与验收物料（独立归档，不入源码）**：
  - 10 秒静音无声实录循环素材（严格只展示已签收交付内容）、Steam 内容调查 AI 辅助改稿与相似性核查留档。

---

## 三、本阶段明确不做什么

- **不**临时加码 Phase 6 的扩展需求（如 4 宠伴舞、手持/背饰新槽位、第 4 套场景、虚拟货币或 8-bit 音效）。
- **不**把付费 DLC 原图打包进官网 `dist/` 安装包、开源 Release ZIP 或 Steam 本体 Depot。
- **不**在未通过三道实机终检前向 Steam 正式分支推包或对外公布超过实际签收清单的资产数量。
- **不**新增隐式遥测埋点或上传用户曲名、音频、本地路径与跨平台身份。

---

## 四、验收命令与三道终检门槛

### A. 自动化构建、资产与全回归校验

```powershell
# 1. 全量资产质检与接触表出图（免费核心 + DLC 完整三套）
py -3 scripts/lint_pet_pack.py --catalog assets/pet/catalog.json --pack assets/pet/core --contact-sheet build-noodle/final_core_contact.png
py -3 scripts/lint_pet_pack.py --catalog assets/pet/catalog.json --pack <DLC_Staging>/PetPacks/club01 --contact-sheet build-noodle/final_club01_contact.png

# 2. 完整 CTest 回归矩阵（非 Steam 隔离构建目录）
cmake -S . -B build-noodle -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF -DY2K_STEAM_BUILD=OFF
cmake --build build-noodle --target Y2Kmeter_Standalone -j 8
$env:Y2KM_TEST_MODE = '1'
$env:Y2KM_DISABLE_OS_AUTOSTART = '1'
ctest --test-dir build-noodle -N
ctest --test-dir build-noodle --output-on-failure --no-tests=error -R '^Y2Kmeter_(pet_pack|pet_state|onboarding|full_v37_p11|achievement_paths|desktop_resident_p02|perf_pacing|winamp|workshop|shortcode_workshop|share_card_p09|video_export_p08)_test$'

# 3. 双配置 Steam 构建自检（隔离目录，不污染 build-noodle 或 dist/）
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_steam.ps1 -Preset steam-ninja
```

### B. 发售前必须全部通过的三道实机终检（任一失败阻断上架）

1. **真实桌面与 DAW 实机检查**：
   - **Win11**：双屏混合缩放（100% / 125% / 150% / 200%）、负坐标、跨屏甩抛、热拔屏、任务栏位置变更、模块抬头消失、点击穿透开关、拖动捕获、托盘召回、全屏自动隐藏与休眠恢复。
   - **macOS**：普通屏 / Retina、Space 切换、透明空隙穿透至后方应用可正常点击、`verify_steam_macos.py --release` 公证后校验通过。
   - **DAW 宿主（VST3 / AU）**：加载含旧嵌入态宠物的旧工程，声音与路由零变化，关闭编辑器无悬空后台任务，无任何商店弹窗。
   - *阻断条件*：漏点、抢焦点、卡在屏外、写错存档任一即阻断发布。
2. **同机 10 分钟性能与资源泄漏对照**：
   - 同机依次实测「无宠 / 旧单宠 / 免费新宠 / DLC 整套新宠」各运行 10 分钟，记录 CPU、消息线程绘制与窗口提交 `p95`、峰值内存、GDI 对象与输入延迟。
   - *通过门槛*：单窗 4× 软件冲刷 `p95 ≤ 6.5 ms`；连续换装与开关衣橱 100 次后缓存回落至 `16 MiB` 软上限内、GDI/内存句柄无持续上涨。
3. **发行差集与回滚演练**：
   - 干净安装与旧版覆盖安装各演练 1 次；逐项核对官网安装包、Steam Windows/macOS 本体 Depot 与独立 DLC Depot 的文件差集（确认本体无付费原图、`dist-steam/content/` 无 `steam_appid.txt`/`*.pdb`）。
   - 全矩阵组合验证：「有包 / 无包 / 仅旧 `5738650` / 双包齐全 / 已购未装 / 离线直启 / 撤销残留文件」提示文案与代显均准确无误。
   - 演练错误 `revision` 撤回并恢复上一兼容索引与包，确认全部用户请求 ID 无损保留。
