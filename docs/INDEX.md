# Y2Kmeter AI 知识库（索引）

> **Y2Kmeter** 是一款开源（GPL-3.0）、免费分发的音频分析 / 计量插件：纯"读取 → 计算 → 绘图"型软件，
> 不修改音频、不含驱动与常驻服务。本文件夹是**面向 AI 助手**的项目知识库，与根目录
> `PROJECT_OVERVIEW.md`（现状导航）配套。两者职责划分：
> - `PROJECT_OVERVIEW.md` —— **现状**：产品是什么、架构分层、代码结构、关键类、业务流、核心约定。改动前先读它。
> - `docs/` —— **开发须知与易错点**：从历史开发过程中提炼出的、对后续开发仍有指导意义的规则 / 约束 / 已知限制 / 待办。按主题拆分，按需查阅。
>
> **阅读顺序建议**：先 `PROJECT_OVERVIEW.md` 定位"改哪个文件、调哪个类"，再按改动主题进对应文档查"有哪些坑、有哪些硬约束、有哪些未完成事项"。
>
> **新会话开场话术**见 [AI_START_PROMPT.md](AI_START_PROMPT.md)（复制粘贴用；含"分段读、别整篇塞上下文"的约束与协作约定）。

## 文件清单

| 文件 | 内容 | 何时读 |
| --- | --- | --- |
| [build-toolchain.md](build-toolchain.md) | 构建目录/命令、vendored JUCE 补丁管理、版本号同步、`ModuleType` 枚举规则、全量构建触发条件、MSVC 特有坑、CRT | 加/删文件、改枚举、升级版本、升级 JUCE、遇链接/增量编译问题 |
| [rendering-gl.md](rendering-gl.md) | GL/OpenGL 渲染架构、**Windows 60Hz 帧节奏（补丁 0010 + `VBlankPacer`）/ ToyBox GPU 批渲染 / 浮窗零闪屏**、组件层性能与 `SoftwareImageType` 规则、Milkdrop 异步扫描避坑、shader 与文本绘制 | 改任何模块绘制、GL 上下文、帧节奏、ToyBox、Milkdrop、Spectrogram3D、着色器 |
| [window-layout.md](window-layout.md) | 窗口行为模型（L/Hide/Stick）、布局锁定、auto-hide 机制、多屏混合 DPI、窗口恢复（全屏防挤压 / macOS 原生全屏异步同步）、**全屏与布局预设的联动**、**Standalone 系统托盘（含 Winamp 生命周期与动态切换）与 Alt+拖拽** | 改窗口几何、拖拽、全屏、预设、多显示器、系统托盘、Winamp 浮窗 |
| [analysis-modules.md](analysis-modules.md) | 分析后端、计量口径、新模块注册清单、Tempo/Key/Recorder/StereoMap 关键设计与已知限制/待办；**§7 v3.1+ 模块控制面板 / 参数系统 / 模块合并映射 / 存档迁移 / 按住慢放 / 示波器音高同步 (`OscilloscopeSync`) / FFT scale / 已知偏差** | 动分析后端、新增模块、给模块加参数、改存档键、改计量口径、续做 Stereo Map |
| [ui-features.md](ui-features.md) | VirtuPet / Toybox / 新手引导 / **底部主题栏与控制栏（优先级排布与宽度让位规则）** / 悬停提示 / i18n / **Winamp & WMP 5-Tab 在线皮肤商店** 的约定与注意点 | 改这些子系统的行为 |
| [engineering-lessons.md](engineering-lessons.md) | 跨主题通用工程教训（Debug 校验、资源判空、线程解耦、模块排他、**Winamp / WMP `.wmz` 皮肤引擎与皮肤商店实测沉淀**） | 任何改动前的通读/复查 |
| [FULL_TEST_SPECIFICATION.md](FULL_TEST_SPECIFICATION.md) | **全量测试规范与验收标准**（5 层测试金字塔、38 套 CTest/基准目标清单、30 枚举模块 × 皮肤/主题/背景/8 语种矩阵、GL vs CPU 像素一致性与 32px 越界裁剪门禁、性能/帧节奏/句柄泄漏 SLA、极端异常音频/窗口/损坏归档/网络焦油坑对抗矩阵） | 新增/重构功能、性能优化前后对比、编写单测、发版 QA 验收 |

## 关键事实速查（版本 / 目录）

- 当前版本：`3.7.6`（CMakeLists `project(Y2Kmeter VERSION 3.7.6)`）。
- 构建目录：Release = `cmake-build-release-visual-studio`；诊断包 RelWithDebInfo = `cmake-build-relwithdebinfo-visual-studio-ninja`。
- vendored JUCE：`third_party/JUCE`（补丁 0001~0015 已打入源码，diff 在 `third_party/juce_patches/`）。
- 全量 16 类存活模块（含 `Stereo Map`）已全面接入场景化布局预设与全风格耦合工艺；Standalone 独享 `WinampModule`（经典 Winamp 2.x `.wsz` + WMP Freeform `.wmz` 双引擎 + 5-Tab 皮肤商店）。
