---
name: execute
description: Y2KMeter C++17/JUCE 开发实现技能。在隔离 worktree 内编码、同步 7 语 i18n、增量构建 Standalone/CTest 并提交中文变更记录。
schedule: "当 Y2KMeter 待办清单或计划阶段进入编码实现时作为主执行阶段。"
---

# 开发实现（Y2KMeter C++17 / JUCE）

在当前隔离的 Git worktree 内全自动完成分配的阶段任务。严禁交互式提问。**过程说明、提交信息与验收总结全部使用简体中文。**

## 工程红线（必读）

动代码前先核对 `PROJECT_OVERVIEW.md` 与相关源文件（涉及构建规则时查本地 `docs/build-toolchain.md`）：

1. **视觉与独立美学**：保持硬边像素 / Y2K 质感，遵守项目皮肤体系（`PinkXP` / `y2k::petui` / `ThemeExclusive`），不做圆角柔化、不做高斯模糊阴影、不破坏现有 18 套皮肤兼容性；纯 CPU `SoftwareImageType` 解码（走 `y2k::winwic::decodeFileSafe`），禁止隐式 Direct2D 图像分配。
2. **Steam / DLC 绝对隔离**：任何 Steam API 或 DLC 判定必须经由 `source/steam/Y2KSteam.h`（`y2k::steam::isDlcInstalled(dlcAppId)` 等运行期注册接口），**绝不允许在共享代码库直接 `#include <steam/...>`**，确保非 Steam 版与 VST3/AU 零依赖、静默降级安全。
3. **兼容与安全**：
   - `ModuleType` 枚举**只追加、不重排**；
   - 任何新增界面文案必须同步补齐 **全部 7 语 `i18n` 文件**（UTF-8 无重复键）；
   - 不随意改动 `third_party/JUCE`（如确需补丁必须按 `third_party/juce_patches/` 规范留存注释与补丁）；
   - 音频线程零分配、零锁、零文件/Steam 调用；
   - 涉及 `VirtuPet` 时必须保持 `Y2KM_TEST_MODE=1` 内存隔离与 `OfflineVideoExporter` 确定性离线时钟兼容。
4. **版本号同步**：只有明确要求升版时才改版本号；改完 `CMakeLists.txt` 版本后必须删除构建目录内 `JuceLibraryCode/*_resources.rc` 再重新 configure。

## 编译与自测流程（在 worktree 内部完成，绝不污染主仓构建目录）

1. **配置与构建**：在当前 worktree 内使用 `build-noodle` 目录（Visual Studio 18 `vcvars64` + Ninja），优先构建受影响的测试目标与 `Y2Kmeter_Standalone`（不跑 `build_installer.bat` / PGO / Steam 全量打包）：
   ```bat
   call "C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat"
   cmake -S . -B build-noodle -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DY2K_INSTALL_PLUGINS=OFF
   cmake --build build-noodle --target Y2Kmeter_Standalone -j 8
   ```
   （若本阶段新增/修改了单测目标，一并构建并执行 `ctest --test-dir build-noodle --output-on-failure`。）
2. **提交变更**：确认编译与单测全绿后，在当前 worktree 内仅提交源码/资源/测试改动（**绝不提交 `build-noodle/`、`.noodle/` 或临时文件**），使用清晰的简体中文提交信息（如 `feat(virtupet): 实现 XXX`）。不要直接合并或推送到 `main` 或 `origin`。
3. **输出总结**：用简体中文列出改动文件、关键设计、编译与单测结果。
