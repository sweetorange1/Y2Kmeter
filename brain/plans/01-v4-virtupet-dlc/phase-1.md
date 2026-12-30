# Phase 1：合规范畴、清权基线与 PetPack v2 加载核

> **状态**：待总经理终审拍板  
> **所属计划**：[overview.md](overview.md)（Y2KMeter v4.0.0 虚拟宠物与 Steam DLC）  
> **预估工作量**：3–4 人日（复杂度：中）  
> **前置依赖**：总经理对《公司宪章》例外与旧池清权策略给出拍板方向（若商业上架尚未批复，本阶段仅在内部隔离分支完成技术基线验证，不做对外承诺或分发）。

---

## 一、阶段目标

1. **建立版权与许可清权台账（商业前置红线）**：
   - 逐项核查 `assets/VirtuPet/`（2,652 文件：20 张 592×368 整表、32 张 38×38 蛋、20×65×2 张 40×40 切帧）、`assets/virtupet_assets.zip` 及 `VirtuPetDex.cpp` / `VirtuPetModule.cpp` 中的角色名与台词，形成可审计的权利台账与**清洁发行白名单**。
   - 记录 `LICENSE`（GPLv3）、`README.md` 与 `third_party/JUCE/LICENSE.md`（AGPLv3/商业许可）的表述差异核查单，供总经理/法务确认实际许可合规路径。
2. **冻结既有行为基线**：
   - 为旧布局恢复、v1 图鉴（`virtupet_dex.xml`）、`intimacySchemaVersion=2` 存档、离线导出官方预设无宠契约与现有 CTest 集合建立回归快照基线。
3. **落地数据驱动的 `PetPack v2` 目录与加载核**：
   - 实现 `PetCatalog`（解析 `catalog.json` 白名单、ID 规范校验、版本与 SHA-256 摘要校验、旧名兼容表）与 `PetPackLoader`（后台安全读包、路径逃逸/超限拦截、纯 CPU 解码、`rig40.v1` 24 帧图集 → 旧 1–33 槽位无损适配器）。
   - 落地自动化资产门禁脚本 `scripts/lint_pet_pack.py` 与一套 100% 原创灰盒/样板测试包（用于验证“同音频输入下套装前后差异”与全量坏包用例）。
4. **建立独立单测 `Y2Kmeter_pet_pack_test`**：覆盖坏包、越界路径、摘要篡改、未知版本、镜像坐标、33 槽映射与假 Steam 后端注入。

---

## 二、涉及文件范围

- **新增 C++ 模块（均编入共享静态库，严格零 Steamworks 头文件依赖）**：
  - `source/ui/modules/pet/PetCatalog.h` / `PetCatalog.cpp`
  - `source/ui/modules/pet/PetPackLoader.h` / `PetPackLoader.cpp`
- **新增工具、资产骨架与单测**：
  - `scripts/lint_pet_pack.py`（像素规范、Alpha 二值化、≤32 色、脚底 `y=39`、锚点越界、8 语 JSON 与接触表生成）
  - `assets/pet/catalog.json` 与 `assets/pet/core/` 最小原创测试/灰盒目录骨架（受控白名单管理，不混入付费原图）
  - `tests/pet_pack_test.cpp`（注册为 `Y2Kmeter_pet_pack_test`）
- **最小范围构建配置修改**：
  - `CMakeLists.txt`（仅将新增 `.cpp` 加入共享源码列表并注册 `Y2Kmeter_pet_pack_test`，不修改 `ModuleType` 枚举、不修改版本号、不动 `Y2Kmeter_installer.iss`）
- **新增内部合规文档（可选入 `brain/`）**：
  - `brain/plans/01-v4-virtupet-dlc/asset-rights-ledger.md`（权利清查与白名单记录）

---

## 三、本阶段明确不做什么

- **不**修改 `VirtuPetModule.cpp` 的物理运动、拖拽、养成状态机或界面绘制（留待 Phase 2）。
- **不**制作或接入衣橱 UI、首启引导改动或付费 DLC 成品美术（留待 Phase 3 / Phase 5）。
- **不**接入真实 Steamworks Depot 构建或修改 `build_steam.ps1` / `Y2Kmeter_installer.iss`（留待 Phase 4 / Phase 5）。
- **不**删除用户本地历史存档，也不在共享代码中 `#include <steam/...>`。
- **不**引入任何运行时 8-bit 音效输出、虚拟货币或加密 DRM 打包。

---

## 四、验收命令与通过标准

在隔离 worktree 的 `build-noodle` 目录执行（先初始化 Visual Studio 18 `vcvars64`）：

```powershell
# 1. 静态资产与协议门禁校验（针对最小原创测试/灰盒包）
py -3 scripts/lint_pet_pack.py --catalog assets/pet/catalog.json --pack assets/pet/core

# 2. 独立构建目录配置与增量编译（禁用默认插件安装，隔离 Steam）
cmake -S . -B build-noodle -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF -DY2K_STEAM_BUILD=OFF
cmake --build build-noodle --target Y2Kmeter_pet_pack_test Y2Kmeter_Standalone -j 8

# 3. 执行新增包加载单测与基线回归检查
$env:Y2KM_TEST_MODE = '1'
$env:Y2KM_DISABLE_OS_AUTOSTART = '1'
ctest --test-dir build-noodle --output-on-failure --no-tests=error -R '^Y2Kmeter_pet_pack_test$'
```

**通过标准**：
1. `lint_pet_pack.py` 返回退出码 `0`，且对故意构造的半透明噪点、超 32 色、脚底偏移、路径越界负例 100% 拦截。
2. `Y2Kmeter_pet_pack_test` 全绿：空包、错 ID、摘要篡改、截断 PNG、尺寸超限、`..` / 符号链接逃逸、未知 schema 版本、镜像锚点、1–33 槽全映射、缺可选槽回退全部稳定通过，零崩溃、零真实磁盘写入。
3. 静态检索确认 `source/ui/modules/pet/` 零 `#include <steam/`，且 `Y2Kmeter_Standalone` 非 Steam 构建产物零 `steam_api64.dll` 依赖。
