# Y2KMeter v4.0.0 虚拟宠物升级与付费 Steam DLC 首轮方案提案（Antigravity）

> **角色**：首轮主笔（Antigravity / Gemini Neon XHigh）  
> **阶段**：Stage 1 `propose`（联合方案研讨首轮提案，待 Codex 第二轮红队拷打与工程反提案）  
> **日期**：2026-12-30  
> **依据基线**：`I:\艾萨克百货大楼公司\00-宪章.md`、`02-产品清单.md`、`09-数据台账/日报/2026-12-28.md` 及本仓 `v3.9.2` 真实源码。

---

## 一、核心诉求与商业 / 口碑平衡

### 1.1 现况诊断：为什么现有 Supporter Pack（`5738650`）创收乏力？

基于 `2026-12-28` 实证台账，Y2K Meter 的基本面呈现出明显的**「高口碑、高入库、低启动、低变现」**结构：

| 指标 | 实证数据（2026-12-28） | 商业含义诊断 |
|---|---:|---|
| Steam 累计入库 | **9,318**（免费许可 9,243 + 激活 75） | 免费开源 + 复古桌搭在 Steam 具备天然吸量能力 |
| Steam 独立启动用户 | **929**（入库→启动转化 **10.0%**） | 大量「喜加一」用户尚未形成每日打开习惯 |
| 活跃用户（DAU） | Steam 日均 **47.1** / 全渠道遥测 **139** | **139/147 ≈ 95% 为 Standalone 桌面态**（VST3 仅 7 / AU 仅 1），桌面陪伴属性远强于 DAW 工具属性 |
| Steam 评测与口碑 | **40 篇评测 / 97% 好评**（近 30 天 96% 特别好评） | 品牌最硬护城河，任何付费设计**绝不能**伤及好评率 |
| 现有支持者 DLC `5738650` | **14 份**（0 退款，毛额 $32 / 净额 $31，售价 $2.99） | 启动用户付费率仅 **1.5%**；静态壁纸/头像 + 7 套 Winamp 皮肤偏「一次性情怀赞助」，缺乏高频桌面可见度与长期消费欲望 |

**核心判断**：要实现总经理「**创造收入 + 售卖融合虚拟宠物模块的 DLC + 添加大量玩法与衍生新资源**」三大目标，v4.0.0 不能再做「静态纪念品压缩包」，而应把 Y2K Meter 的核心差异化资产——**音频实时驱动 + 无框透明桌面悬浮 + 18 套 Y2K 美学皮肤 + 4K/120fps 离线 MV 导出**——与 Steam 上已被验证高付费率的「**桌面挂机陪伴 / 桌搭收藏（Desktop Companion）**」赛道深度融合。

### 1.2 「免费本体 vs 付费 DLC」切割铁律

坚守一条不可动摇的社区底线：**只卖「高密度原创内容与情绪表达资产」，绝不阉割引擎核心、绝不锁专业音频工具、绝不做订阅或抽卡（Gacha）**。

| 维度 | 免费本体（v4.0.0 Free Core，永久免费开源 GPL-3.0） | 付费 Steam DLC（暂定名：*VirtuPet: Underground Club Expansion*） |
|---|---|---|
| **定位** | 完整的 VirtuPet 2.0 系统底座与日常陪伴体验，零弹窗催氪、零功能降级 | 100% 原创 Y2K 亚文化像素内容扩展包 + 桌面微缩音乐舞台与乐队豪华资产库 |
| **宠物物种** | 保留现有 20 基础物种 + 新增 **4 只原创免费基础物种**（零门槛体验新版分层换装与进化系统） | **16–20 只 100% 原创高规格物种**（4 大亚文化家族），含 **3 条听歌口味进化分支 + 隐藏异色**（合计 **48–60 种独特外观形态**） |
| **分层装扮衣橱** | 完整 5 槽位换装引擎 + **18 件**免费基础像素饰品（基础耳机、墨镜、帽子、简单光环） | **120+ 件** DLC 专属像素饰品（头饰 / 脸饰 / 手持乐器 / 背饰 / 音频动态光环 / 专属索引色板），含音频实时发光/旋转动态饰品 |
| **桌面微缩场景 & 家具** | 完整微缩舞台放置框架 + **1 套**基础任务栏地垫 + **3 件**免费基础家具 | **6 套主题微缩舞台** + **30+ 件音频联动可交互家具**（黑胶唱盘、TR-808 鼓机、CRT 监控墙、自动贩卖机、磁带塔等） |
| **玩具 / 零食 / 小游戏** | 现有 2 款玩具 + 5 种零食 + Beat Catch + 新增 1 款免费节拍小游戏（BPM Tap） | **+6 款物理/音频交互新玩具** + **+12 种亚文化像素零食** + 专属黑胶搓盘/合成器互动玩法 |
| **多宠编队 & 演出特效** | 单宠主力深度养成 + 最多 **2 只**免费同屏陪伴 + 现有 4 套羁绊动作 | 解锁 **4 宠地下乐队编队模式（4 频段分工演奏）** + **8 套全舞台 Drop 必杀合体演出特效** |
| **MV 导出与分享卡** | `OfflineVideoExporter` 4K/120fps 导出、桌搭分享卡、社区预设分享 **100% 免费不锁** | 附赠专属 MV 像素边框印章/乐队特写演出资产；支持在 MV 中完整导出已购 DLC 穿搭与舞台 |
| **Steam 成就** | 现有 19 条及 v4.0.0 新增 Steam 成就 **100% 可在免费本体内解锁**，绝不破坏老玩家全成就丝带 | DLC 内置本地「**地下收藏馆像素奖杯架**」（可摆进桌面家具炫耀），不强绑付费 Steam 成就 |

### 1.3 定价区间、Steam 商店转化与收入测算

1. **定价区间建议**：
   - **主推档位：`$4.99`（国区 ¥18–¥22；首发 / 冬促 20% OFF 折后 `$3.99` / ¥15–¥18）**。
   - **对标合理性**：Steam 桌面陪伴赛道中，*Desktop Mate* 单角色 DLC 卖 $14.99 引发差评潮，而 *Spirit City: Lofi Sessions* / *Rusty's Retirement* 档位在 $3.99–$6.99 之间口碑极佳。以 **$4.99 一次性买断**交付「16+ 原创进化物种 + 120+ 饰品 + 30+ 家具 + 6 舞台 + 乐队合奏」，在 Steam 评测区极易形成「这价格简直在做慈善 / 必须补票支持独立作者」的正向自来水效应。
2. **Steam 商店非入侵式转化漏斗**：
   - **衣橱/图鉴内「10 秒实时试穿预览（Live Try-On）」**：未购用户在衣橱与微缩舞台面板可直接点选带 `DLC` 像素角标的物品，在独立预览窗内看自家宠物穿上并随当前音乐蹦迪 10 秒，产生强烈「好配我桌面」的拥有欲。
   - **一键拉起 Steam Overlay**：点击「前往 Steam 查看扩展包」直接调用现有 `y2k::steam::activateOverlayToWebPage(...)`（仅在 Steam Standalone 构建显示；官网/GitHub 非 Steam 版保持干净开源体验，仅在扩展说明页温和标注来源）。
   - **捆绑包抬升 ARPU**：上架 **Complete-the-Set Bundle（`5738650` + 新 VirtuPet DLC，享 15% 折上折）**，用新 DLC 反向带动旧 Supporter Pack 销量。
3. **分情景收入测算（诚实区间，注明前提假设）**：
   - 以现有基盘叠加 v4.0.0 短视频/冬促推广，假设发售后 90 天内累计独立启动用户达 **2,500–6,000**（现有 929，配合 14 天抖音排期 + YouTube Shorts + Steam 更新可见度回合）：
     - **保守情景**（启动 2,500 × 付费率 5% = 125 份 × 均净价 $3.2）：毛收 ~$570 / Steam 分成后净收 **~$400**；
     - **中性情景**（启动 4,000 × 付费率 8% = 320 份 × 均净价 $3.5 + 捆绑带动）：净收 **~$1,120–$1,500**；
     - **破圈情景**（宠物乐队/听歌进化短视频在 B站/抖音/Shorts 出现 10 万+ 播放爆款，启动破 15,000 × 8% = 1,200 份）：净收 **$4,200+**。

### 1.4 与《公司宪章》及老支持者（`5738650`）的衔接方案

1. **《公司宪章》第一条冲突说明与修订建议（需总经理终审拍板）**：
   - 现状冲突：`00-宪章.md` 第一条写明「所有插件与软件一律免费开源，盈利只接受用户自愿捐赠」「对外文案不得出现购买/售价/限时优惠」。而实证 `02-产品清单.md` 已推出 Steam 付费 DLC `5738650`，且本次任务明确以付费 DLC 创收。
   - 衔接方案：建议总经理在终审拍板时，为 `00-宪章.md` 第一条追加**《Steam 内容扩展 DLC 例外条款》**：
     - 软件本体、全套专业音频分析仪与全部 C++ 源代码继续**永久免费开源（GPL-3.0）**，绝不做订阅制或功能阉割；
     - 允许在 Steam 平台以独立专有版权资产包形式发行**非核心功能向的视觉/桌宠/美学内容扩展 DLC**，Steam 商店页遵循平台规范使用合规的售价与折扣展示；官网 `iisaacbeats.cn` 维持百货大楼视觉道具与免费下载基调不变。
2. **老支持者（`5738650` 已购 14 位早期真爱粉）回馈与衔接**：
   - 定位区隔：`5738650`（$2.99）保持「初代赞助纪念包（4K 壁纸 / 头像 / 7 套 Winamp 皮肤）」不变，**绝不背刺降价或下架**。
   - **免费专属赠礼（零成本高好感）**：主程序复用现有 `y2k::steam::isDlcInstalled(5738650)` 与 `findSupporterDlcSkinDirs()` 检测，凡已安装 `5738650` 的老用户，在 v4.0.0 自动免费获赠一套「**初代百货大楼 VIP 纪念宠物套装**」（黄金频谱皇冠头饰 + 艾萨克霓虹工牌 + 液态铬银迷你音箱家具），并在宠物档案卡亮起金色像素徽章；同时通过 Complete-the-Set Bundle 享受购买新 DLC 的额外折扣。
3. **重大合规与版权红线声明（必须前置警示）**：
   - 核查代码发现：现有免费本体 `assets/VirtuPet/role_cut_by_xlsx_40x40/` 的 20 个物种（`Mametchi`、`Kuchipatchi`、`Mimitchi` 等，源图位于 `assets/VirtuPet/role/Game Boy _ GBC - VirtuPet - *.png`）源自经典 GBC 电子宠物精灵素材。
   - **硬性红线**：v4.0.0 付费 DLC 的**所有**物种、配饰、家具、舞台、玩具、文案与音效必须为 **100% 原创 IP**（深耕艾萨克百货大楼「地下音频硬件 / VHS / 模拟恐怖 / 赛博哥特」美学），**严禁**包含或二次衍生任何第三方版权形象；且建议排期在后续免费更新中逐步用原创基础物种替换/隔离历史素材（此点将在第六节提交 Codex 红队重点审查）。

---

## 二、现有 VirtuPet 能力基线盘点（绝不重复造轮子）

经实读 `VirtuPetModule.h/.cpp`、`VirtuPetDex.h/.cpp`、`VirtuPetStage.h`、`Y2KSteam.h`、`WinampSkinMuseum.h/.cpp` 及 `OfflineVideoExporter.cpp`，当前 `v3.9.2` 仓库已建成相当厚实的桌宠基础设施：

| 子系统 | 已有代码与能力真相 | v4.0.0 复用与演进策略 |
|---|---|---|
| **无框逐像素透明舞台** | `VirtuPetModule`（`usesCustomFramelessChrome()=true`，`requiresAlwaysFloating()=true`）；Windows 走 `WS_EX_LAYERED + UpdateLayeredWindow` 纯 CPU 绘制（零 GL 争抢），支持 `1x(40px)..4x(160px)`、点击穿透、全屏自动隐藏、托盘收起与 `WindowMotion` 开关动画 | **复用渲染契约**；重点重构多宠/家具承载方式以防多窗 GDI 性能爆炸 |
| **多表面着陆与桌面物理** | `DesktopStageCallbacks::getLandingSurfaces()` 自动收集任务栏上沿、主窗口模块抬头、底部控制区、其他浮窗顶沿；支持拎起甩抛（`tossVx_/tossVy_`）、重力坠落、自主跳上平台（`tryAutonomousPlatformHopNow`）、边缘坐下晃脚 | **直接复用**；新增微缩家具作为可交互落脚点/锚点 |
| **60Hz 音频深度联动** | `AudioTelemetry`（`rms` / `bass 35–120Hz` / `mid 300–3000Hz` / `high 6–16kHz` / `truePeakDb` / `stereoBalance` / `phaseCorr` / `bpm`）；3 档响应模式 + `grooveBeatStreak_` 连击 + 削波/反相互动急救员（`clipAlert` / `antiPhaseAlert`） | **直接复用**；扩展为「频段基因采集（驱动进化）」与「多宠 4 频段分工合奏」输入源 |
| **18 套皮肤与专属舞台** | `VirtuPetStage.h` 已覆盖全部 18 套 `SkinId`（`index() 0..17`）的 `Theme Exclusive` 程序舞台；`y2k::petui` 已封装全 18 皮肤异形圆角/斜角弹窗外壳与标题栏 | **直接复用** `y2k::petui` 打造新衣橱/微缩舞台/贩卖机弹窗，保证 18 皮肤零视觉割裂 |
| **听歌吐槽与口味画像** | SMTC/Winamp 歌名联动（切歌吐槽、单曲循环计数 `favoriteTrackTitle_`）+ 6 类 `MusicTastePersona`（低音/深夜Lo-Fi/高频电子/混音纠错/杂食） | **激活沉睡资产**！将目前仅作文字展示的 `MusicTastePersona` 升级为驱动物种分支进化的核心游戏机制 |
| **养成、互动与图鉴** | 饥饿/健康双条、拉便便冲水、生病喂胶囊、5 种程序绘零食（含本命零食暴击）、悬空逗宠、鼠标揉头、2 款玩具（弹力球/迷你磁带）、Beat Catch 抛接、Lv.1–Lv.9 羁绊（4 套专属动作）、`DexStore`（`virtupet_dex.xml` 持久化 + 档案卡） | **无损兼容旧存档**（`schemaVersion 1 → 2`）；在既有日常循环上嫁接 Beat Bits 经济、衣橱与进化树 |
| **离线导出与 Steam 隔离** | `OfflineVideoExporter` 已支持 `setOfflineDeterministicClock(true)` + `advanceOfflineTimeTo()` 递归驱动所有 `VirtuPetModule`；`Y2KSteam` 运行期函数表注册实现 VST3/非 Steam 零符号；`WinampSkinMuseum` 已沉淀 4 层 DLC 目录自动发现（`Tier 0` 环境变量 / `Tier 1` SteamAPI / `Tier 2` exe 相对路径 / `Tier 3` `libraryfolders.vdf`） | **直接复用并抽成公共 `PetDlcDiscovery`**；导出引擎同步接入新穿搭/舞台/多宠状态 |

**现状 4 大关键缺口（v4.0.0 主攻方向）**：
1. **单文件技术债严重**：`VirtuPetModule.cpp` 已达 **11,021 行**、`VirtuPetModule.h` 1,073 行，且 `kTotalSpeciesCount = 20` 与 33 个动画槽全部硬编码，无法动态加载 DLC 资源包。
2. **外观与场景零自定义**：用户无法给宠物穿戴饰品、换色板、搭桌面场景，导致「看三天就腻」，缺少晒图差异化。
3. **满级即失活**：Lv.9 之后无长线目标，无听歌产出→解锁收藏的正反馈闭环。
4. **单宠孤岛限制**：`PluginEditor.cpp` 多处（`hasActiveVirtuPet()`、托盘隐藏、最小化）按单只宠物假设编写，无法形成多宠互动与乐队视觉奇观。

---

## 三、虚拟宠物 2.0 玩法体系设计

围绕「**桌面低打扰日常挂机 + 强个性化表达 + 音乐深度耦合 + 短视频天然自传播**」四个目标，设计五大闭环玩法模块：

### 3.1 日常挂机正反馈循环：「听歌产币 → 地下贩卖机 → 养成/换装/搭棚」

```text
  [播放音乐 / DAW 混音 / 桌面挂机]
                │  (AudioTelemetry + musicCompanionSeconds_)
                ▼
  产出「节拍比特 (Beat Bits)」+ 三色音素（Bass红 / Mid紫 / High青）
                │
                ├──► 驱动【听歌基因进化树】（幼体 → 3 支线成体 → 异色变异）
                │
                ├──► 投入【B-1F 地下像素贩卖机】（纯游戏内币，零真钱抽卡）
                │        ├─ 兑换特色像素零食 / 家具摆件 / 免费基础饰品 / 进化催化剂
                │        └─ DLC 持有者：支持「游玩解锁」或一键开启「创意沙盒全解锁」
                │
                └──► 打造专属【穿搭 + 微缩音乐棚 + 4 宠乐队】
                         │
                         ▼
         [P08 一键 4K60 MV 导出] / [P09 一键桌搭分享卡] / [预设短码分享]
                         │
                         ▼
                短视频/社媒裂变 ──► 带来新用户与 DLC 购买转化
```

- **温和防焦虑设计**：延续 Y2K Meter 零惩罚理念，不听歌不会饿死掉级；听歌/混音时 Beat Bits 产出速度 **2.5×**，遇到高能 Drop 或完成 Beat Catch / 揉头 / 急救安抚可获即时奖励包，让 DAW 混音师与普通听歌党挂机一整天都有清晰成长感。

### 3.2 「听歌基因进化与异色变异」（Audio-Driven Evolution）

彻底激活已有的 `MusicTastePersona` 数据，赋予每只原创物种 **3 阶段形态成长**：
1. **蛋（Egg）→ 幼体（Rookie，Lv.1–Lv.3）**：所有新领养物种从复古软盘/磁带蛋孵化。
2. **听歌基因分化（成体 Adult，Lv.4 触发）**：根据孵化至 Lv.4 期间累积占比最高的音素，自动分化为 3 条视觉迥异的终极形态（也可后续在贩卖机用「频率重录卡带」随时重塑分支，不锁死试错）：
   - **808 低音分支（Sub-Bass Form）**：更敦实重型，带像素低音炮/地震波纹特征；
   - **高频故障分支（Glitch Treble Form）**：尖锐赛博轮廓、带 RGB 色散裂隙与像素闪电；
   - **深夜模拟分支（VHS Lo-Fi Form）**：慵懒模拟恐怖/霓虹夜猫气质，自带扫描线与复古显像管微光。
3. **满级异色（Chroma / Holo，Lv.9 或达成特定听歌里程碑解锁）**：通过索引色板重映射（Palette LUT）解锁「CRT 绿磷光」「VHS 反相负片」「千禧液态银」等高收藏价值异色形态。
- **短视频传播卖点**：*「给桌宠连听 3 天 Phonk，它居然进化成了低音炮魔物！」* —— 极强话题性与用户二创欲。

### 3.3 五槽位分层像素衣橱（Layered Paper-Doll Wardrobe）

采用**数据驱动分层叠加**，任何物种（含基础免费 + DLC 物种）皆可自由混搭 5 个槽位：
1. **Head（头饰）**：像素监听耳机、CRT 显示器头盔、猫耳赛博天线、黄金皇冠、VHS 磁带帽等；
2. **Face（面饰）**：Y2K 像素墨镜、红蓝 3D 眼镜、故障马赛克眼罩、模拟恐怖扫描目镜等；
3. **Handheld / Back（手持乐器 & 背饰）**：像素键盘合成器、电吉他、打碟唱机、故障像素羽翼、悬浮 MiniDisc 碟片等；
4. **Aura / Beat FX（音频特效光环）**：仅在有音频信号时点亮的底层/顶层特效（像素迷你频谱环、跳动 EQ 翅膀、VHS 时间码 `REC ●` 浮标、音符残影拖尾）；
5. **Palette Tint（色板与皮肤同步）**：支持「跟随当前 Y2K 皮肤主题色自动重染色」「原色锁定」「高饱和撞色预设」。

### 3.4 桌面微缩音乐棚与音频联动家具（Desk Diorama & Living Props）

突破单纯「宠物贴在任务栏上走来走去」的单调感，允许用户在任务栏上沿或独立小舞台条上布置 **1–3 件微缩像素家具 + 1 套舞台地台**：
- **家具会听歌**：低音震动音箱振膜、高频闪烁霓虹招牌、鼓机 LED 跑马灯严格卡拍 `bpm`、CRT 监控墙随频谱实时跳动微缩波形。
- **宠物会用家具**：宠物巡逻到家具附近时自主触发专属交互状态——跳上 DJ 台打碟、钻进 CRT 电视屏幕探头张望、坐在复古沙发戴耳机摇摆、在自动贩卖机前投币接像素汽水。
- **一键藏/显与极简开关**：保留「纯宠无背景模式」，绝不强迫极简桌搭用户摆放家具。

### 3.5 地下多宠乐队模式（Band Squad）与实用伴侣玩法

1. **多宠频段分工合奏（免费最多 2 只 / DLC 解锁 4 宠完整乐队）**：
   - 用户可为同屏每只宠物指定音乐职责：`Kick/Bass 鼓手`、`Mid/Vocal 主唱`、`High/Hat 合成器手`、`Drop/Peak VJ`；
   - 放歌时各司其职按不同频段节拍弹跳演奏；当 `grooveBeatStreak_` 叠满或检测到音乐 Drop 时，触发 **Band Drop Encore**（全队同步跳跃 + 舞台故障闪光/黑胶雨演出）；
   - 静音待机时，宠物之间会互相打招呼、互扔像素弹力球、排排坐晃脚，产生极强的桌面“活物感”。
2. **新增音频交互小游戏与混音专注伴侣**：
   - **BPM Tap Jam（免费）**：跟着当前歌单或节拍器按节奏轻点宠物，攒连击掉 Beat Bits；
   - **Mini Turntable Scratch（DLC 玩具联动）**：拖住迷你黑胶家具来回搓盘，触发复古像素火花与宠物惊呼打碟动作；
   - **Mix / Focus Buddy（免费工具联动）**：开启番茄钟或混音护耳提醒，宠物戴上监听耳机进入静音专注态，每 45 分钟或连续削波/过响时举像素牌提醒休息，把音频工具用户自然转化为桌宠日活用户。
3. **预设分享与 MV 导出深度打通**：
   - 宠物穿搭、微缩舞台配置、乐队编队支持直接一键生成 **P08 4K/120fps 竖屏/横屏宠物乐队 MV** 与 **P09 桌搭分享卡**，并可随 `Y2KPresetPackage` 导出短码分享（DLC 资产仅写入安全符号 ID，未购者自动用免费资产占位，零盗版扩散）。

---

## 四、DLC 专属高价值内容与海量新资源规划

### 4.1 资产规模总目标（严格 100% 原创 IP）

| 资产大类 | 免费本体 v4.0.0 新增 | 付费 DLC 专属总量 | 视觉与交互亮点 |
|---|---:|---:|---|
| **原创宠物物种** | **4 只**（入门体验 40×40 分层骨架） | **16 只**（4 大亚文化家族 × 4 只）× 3 听歌进化分支 + 异色 = **48+ 形态** | 100% 原创，零第三方版权隐患 |
| **分层像素配饰** | **18 件**（每槽位 3–4 件基础款） | **120+ 件**（头 30 / 脸 24 / 手持背饰 36 / 音频光环 18 / 专属索引色板 16） | 支持跨物种通用锚点 + 音频驱动动态帧 |
| **微缩舞台主题** | **1 套**（基础任务栏像素地垫） | **6 套**完整主题微缩舞台（地台 + 氛围前景 + Drop 特效） | 地下黑胶店 / CRT 模拟恐怖机房 / 90s 涩谷唱片墙 / 千禧银铬舱 / 深夜便利店屋顶 / B-10F 地下实验室 |
| **音频联动家具** | **3 件**（基础音箱/盆栽/坐垫） | **30+ 件**（小道具 14 + 中家具 10 + 大型交互台 6） | 全部带 `idle` + `beatHit` + `petInteract` 动画状态 |
| **像素玩具 & 零食** | 现有 2 玩具 + 5 零食 | **+6 款**物理/交互玩具 + **+12 种**亚文化像素零食 | 黑胶唱盘、激光笔、故障魔方、迷你合成器、像素鱼缸、街机摇杆 |
| **Drop 必杀演出 & 音效包** | 现有 4 套羁绊动作 + 极简基础音效 | **8 套**乐队合体 Drop 演出特效 + **4 套**复古硬件音效主题（60+ 轻量音效） | Game Boy DMG / NES / Win95 SoundBlaster / VHS 机械键声（默认静音可选开） |

### 4.2 四大原创亚文化物种家族设计（紧扣宪章美学红线）

1. **模拟硬件族（Analog Hardware）**：*Cassette Imp（卡带小魔）*、*CRT Mimic（显像管幽灵）*、*MiniDisc Beetle（MD 甲虫）*、*Patch-Cable Slime（跳线史莱姆）*；
2. **故障与模拟恐怖族（VHS & Analog Horror）**：*Static Moth（雪花飞蛾）*、*Tracking-Error Cat（磁头错位猫）*、*Dead-Pixel Phantom（坏点幽灵）*、*Scanline Spider（扫描线蜘蛛）*；
3. **赛博哥特锐舞族（Cybergoth Rave）**：*808 Bass Hound（低音猎犬）*、*Acid Smiley（酸性笑脸怪）*、*Chrome Bat（铬银蝙蝠）*、*Sub-Woofer Toad（重低音蟾蜍）*；
4. **艾萨克百货灵体族（Dept. Store Relics）**：*Barcode Sprite（条形码精灵）*、*Escalator Ghost（扶梯小鬼）*、*Vending Golem（贩卖机魔像）*、*Price-Tag Pup（价签幼犬）* —— 直接呼应官网地下 `-1F ~ -10F` 世界观与 ARG 彩蛋！

### 4.3 像素规格与数据驱动分层结构（对齐宪章 `32×32` 红线与现有 `40×40` 画布）

- **画布与红线统一规则**：
  - **角色主体严格落在 `32×32 px` 安全框内**（契合 `00-宪章.md` 第三条 `32×32 px RGBA` 规范），居中贴底嵌入 **`40×40 px` 逻辑帧网格**（左 4px / 右 4px / 顶 8px 留给头饰、天线与跳动不裁切，脚底严格对齐 `y = 39`）。
  - **硬边美学刚性校验**：1–2px 硬实色描边、**禁止任何 Alpha 羽化抗锯齿**（`alpha ∈ {0, 255}`）、**禁止线性渐变与高斯模糊**、采用高饱和 Y2K 16–32 色索引调色板（预留 `Slot 1..3` 为主/辅/发光色以便支持主题动态染色与异色 LUT 替换）。
  - **配饰画布**：统一 `40×40 px` RGBA 透明图层 + 物种清单中的逐帧/逐状态锚点偏移表 `anchors: { head:[dx,dy], face:[dx,dy], hand:[dx,dy], back:[dx,dy] }`，实现 `16 物种 × 120 饰品` 零重画自动对齐。
  - **家具 / 道具画布**：`16×16`（零食/徽章）、`32×32`（小道具/玩具）、`48×48`（中家具）、`96×48`（大舞台/DJ 台）。
- **紧凑 `PetPack v2` 图集格式（根治散文件爆炸）**：
  - 放弃旧版单物种 33 槽 / 130 个散碎 PNG 的重资产结构，新版统一为 **「12 核心动画槽 + 4 可选进阶槽」**（`idle, walk, bounce, eat, sleep, happy, startled, alert_clip, sit_edge, interact_prop, band_play, drop_encore` + 4 可选槽），每槽 2–4 帧，单形态仅 **28–36 帧**，打包为**单张 `256×256` RGBA PNG Sprite Sheet Atlas（~10 KB）** + `species.json`！
  - 目录结构范例（位于独立 DLC Depot 根 `<InstallDir>/Y2KMeter_VirtuPetDLC/`）：
    ```text
    Y2KMeter_VirtuPetDLC/
      pack_manifest.json          # 版本号、DLC AppID、资产校验清单
      loc/                        # 独立 8 语内容翻译（en, zh-CN, zh-TW, ja-JP, ko-KR, es-ES, pt-BR, ru-RU）
      species/<id>/
        species.json              # 进化分支、锚点、默认色板、音频反应参数、台词键
        atlas_rookie.png          # 幼体图集
        atlas_bass.png            # 低音分支图集
        atlas_glitch.png          # 故障分支图集
        atlas_lofi.png            # 深夜分支图集
      accessories/
        accessories.json          # 120+ 饰品槽位、Z序、音频响应规则
        atlas_head.png / atlas_face.png / atlas_hand.png / atlas_aura.png
      diorama/
        stages.json / props.json  # 6 舞台 + 30+ 家具图集与互动热区
      toys_snacks/
        toys.json / snacks.json
      sfx/
        banks.json                # 程序合成参数表 + 轻量 16-bit PCM 短采样
    ```

### 4.4 AI + 脚本混合批量量产与质检管线

**坦诚前提**：纯文生图 AI 无法稳定生成多帧像素对齐且无脏边的 32×32 精灵动画。因此采用 **「分层模块化 + AI 概念原画 + Python 像素化后处理 + 程序化派生帧 + 少量母帧精修」** 的务实管线：
1. **静态高复用资产（120 饰品 + 30 家具 + 18 玩具零食，占比 >75%）**：
   - 使用统一风格 Prompt + 参考色卡批量生成母图（Nano Banana / ComfyUI 像素 LoRA）→ Python 批处理脚本自动执行：去背 → 最近邻降采样至 `16/32/40/48` → Alpha 二值化（消除半透明糊边）→ 强制量化至 Y2K 调色板 → 自动补齐 1px 硬轮廓 → 自动拼装 Atlas 并输出 `contact_sheet.png` 供人工 5 分钟批量抽检淘汰。
2. **动态物种（16 物种母帧 → 程序化扩帧）**：
   - 每只物种仅需精修 **4–6 张核心关键母帧**（待机 2 帧 / 走步 2 帧 / 欢呼 1 帧 / 吃惊 1 帧），其余状态（呼吸挤压、眨眼、低音蹦跳、削波抖动、故障扫描错位、边缘晃脚、3 分支部件拼装、异色 Palette LUT 替换）全部由 Python/Aseprite 脚本确定性批处理生成并打包 Atlas，手工绘帧成本压缩 **70%+**。
3. **CI 级资产质检脚本（`scripts/lint_pet_pack.py`）**：
   - 自动化拦截：非整数尺寸、脚底未贴齐 `y=39`、残留 `1..254` 半透明噪点像素、超过 32 色、锚点越界、JSON 字段缺失、8 语 `loc/*.json` 缺键、版权黑名单词检出。

---

## 五、技术架构初稿（基于 JUCE C++ / 纯 CPU / 18 皮肤 / 7 语 / Steam 隔离）

### 5.1 拆解 11,021 行单体：`source/ui/modules/pet/` 分层模块划分

严禁继续向现有 `VirtuPetModule.cpp`（11,021 行）堆砌新玩法，v4.0.0 优先拆分 8 个高内聚子模块：

```text
source/ui/modules/pet/
├── PetTypes.h                 # 纯数据结构：物种/形态/槽位/锚点/家具/编队/经济状态
├── PetPackLoader.h/.cpp       # 数据驱动加载器：PetPack v2 Atlas + Legacy 40x40 适配器 + Palette LUT
├── PetDlcDiscovery.h/.cpp     # 4 层零 Steam 符号 DLC 自动发现（泛化自 WinampSkinMuseum.cpp）
├── PetSimulation.h/.cpp       # 确定性 20Hz 模拟核（物理/需求/Beat Bits/进化/玩具/家具交互）
├── PetRenderPipeline.h/.cpp   # 纯 CPU SoftwareImageType 多层合成器 + 脏键帧缓存 + 整数倍最近邻缩放
├── PetSquadCoordinator.h/.cpp # 多宠编队协调器（站位防重叠、4 频段分配、Drop 同步、批量托盘/全屏控制）
├── PetWardrobeDialog.h/.cpp   # 衣橱 / 地下贩卖机 / 微缩舞台编辑器（复用 y2k::petui 适配全 18 皮肤）
└── PetChiptuneSfx.h/.cpp      # 可选轻量 8-bit 音效子系统（仅 Standalone，防回环自激策略待 Codex 裁决）
```

### 5.2 关键技术约束落地设计

1. **纯 CPU `SoftwareImageType` 与零 Direct2D / 零卡顿渲染**：
   - 所有 Atlas 解码统一走 `y2k::winwic::decodeFileSafe`（Windows WIC 纯 CPU 解码）与 `juce::SoftwareImageType`，**严禁**触发 JUCE 8 Direct2D 位图创建与 `Image::rescaled`。
   - **多层合成缓存（Composite Sprite Cache）**：每次换装、切换色板或动画帧变更时，才在 `40×40` 源分辨率下执行一次 6 层软件 Blit（主体 + LUT 重染色 + 4 层饰品），缓存为单张 `40×40` `SoftwareImageType`（按 `species + form + animFrame + equipHash + paletteHash + appearanceGen` 索引，LRU 上限 128 张 ≈ 800 KB 内存）；绘制到屏幕时仅做一次整数倍最近邻缩放，保持 20Hz 绘制 CPU 占用极低。
2. **18 套视觉皮肤与 `Theme Exclusive` 全兼容**：
   - 衣橱、贩卖机、微缩舞台配置窗口、图鉴升级版全部复用 `VirtuPetDex.h` 中成熟的 `y2k::petui::drawDialogShell` / `drawDialogTitleBar` / `computeSafeContentInsets` 管线与 `PinkXP::SymbolGlyphs::drawText`，确保在全部 18 套皮肤（像素经典、Windows 经典/月神、千禧金属、现代、玻璃、霓虹、CRT 及 9 套千禧子皮肤）下无切角泄漏、无字体模糊。
   - 宠物色板新增 `Theme Sync` 模式，订阅 `PinkXP::getAppearanceGeneration()` 自动重算索引色板 LUT，实现宠物本体与 18 皮肤/自定义调色板一键协调。
3. **7+1 语 i18n 双层解耦**：
   - **系统框架 UI 文案**（衣橱、贩卖机、乐队界面、新设置项）合入主仓库 `i18n/{zh-CN,zh-TW,ja-JP,ko-KR,es-ES,pt-BR,ru-RU}.lang`，继续由 `y2k::tr` / `y2k::trf` 驱动，与 `y2k::i18n::getGeneration()` 缓存联动。
   - **DLC 资产内容文案**（16+ 物种名、简介、120 饰品名、30 家具名、物种专属台词）存放在 DLC 目录 `loc/<code>.json`，随 `PetPackLoader` 懒加载并挂接 `y2k::i18n::subscribe()` 实时切换语言，缺键自动回退英文 `en`，避免主仓库 `.lang` 无限膨胀及提前泄露未发布 DLC 资产清单。
4. **离线视频导出（`OfflineVideoExporter`）确定性契约**：
   - `FloatingModuleSnapshot` 扩展携带完整的 `PetSquadSnapshot`（多宠位置、穿搭装备 ID、进化形态、舞台/家具布局、随机种子）；
   - `PetSimulation` 全量逻辑由 `advanceOfflineTimeTo(double simTimeSec)` 严格按 `1/20s` 确定性步进（含粒子、家具律动、乐队 Drop 演出），严禁读取 `juce::Time::getMillisecondCounter()` 或非确定性全局随机数；
   - 音频线程零交互：所有 `AudioTelemetry` 快照仍由消息线程或离线导出循环单向注入。
5. **Steamworks 隔离与 DLC 资产自动发现（严守 `STEAM_OVERVIEW.md` 五条不变量）**：
   - 共享静态库 `Y2Kmeter_SharedCode` 与 `VST3 / AU` 目标**严禁引入任何 `steam/*.h` 或 `steam_api64.dll` 依赖**。
   - `PetDlcDiscovery` 抽象 `WinampSkinMuseum.cpp` 现有已验证的 4 层发现链路：
     - **Tier 0**：环境变量 `Y2K_PET_DLC_DIR`（供 CTest 离线自动化单测与 4K 视觉验收）；
     - **Tier 1**：Steam Standalone 且 `y2k::steam::available() && y2k::steam::isDlcInstalled(kSteamVirtuPetDlcAppId)` → `getAppInstallDir(4972120)`；
     - **Tier 2**：当前可执行文件 / macOS `.app` 相对路径（支持免 Steam 离线直启）；
     - **Tier 3**：纯只读解析 Steam `libraryfolders.vdf` + `appmanifest_4972120.acf`（零 Steam SDK 依赖，让 DAW 内 VST3/AU 也能读取正版已装 DLC 资产）。
   - `Y2KPresetPackage` 延续 `isSupporterDlcSkinFile()` 保护机制：导出工坊预设与短码时，仅写入 `dlcAssetRef` 逻辑 ID，绝不打包拷贝任何付费 DLC PNG/JSON 文件。

---

## 六、提交给 Codex（第二轮红队审查）的 5 个尖锐问题

以下 5 个问题直指本项目最容易在工程实现、性能、工期、合规或商业转化上踩大坑的死穴，请 Codex（`gpt-6.3-astra Max`）核查真实 C++ 源码后不留情面地拷打并给出工程反提案：

1. **【合规、防盗版与开源边界】历史 20 物种的 GBC 版权地雷 + GPL-3.0 下 DLC 发现机制的防拷贝尺度**
   - 现状：当前仓库 `assets/VirtuPet/role` 明确存在 `Game Boy _ GBC` 精灵表与经典角色名（`Mametchi` 等）；且 `WinampSkinMuseum.cpp` 的 `Tier 2/3` 离线文件扫描不做强 Steam DRM 校验。
   - 拷打问题：① 若 v4.0.0 用付费宠物 DLC 冲刺 Steam 商业推广与商店曝光，免费本体残留的 20 个 GBC 角色是否构成必须前置拆除的高危法律雷区？② 对于 `$4.99` 的主力创收 DLC，我们应该完全沿用 `5738650` 的「有文件夹即加载（离线/VST3 友好但文件被拷贝即可免费用）」，还是在 Steam Standalone 下对核心 DLC 特性/乐队槽位走 `isDlcInstalled()` 强门控（或做加密打包/清单签名）？在开源 GPL-3.0 协议下，哪种边界最稳妥且不惹恼玩家？

2. **【11,021 行单体拆分与多宠渲染性能悬崖】独立多浮窗 vs 单条统一任务栏透明舞台窗口？**
   - 现状：`VirtuPetModule.cpp` 已高达 11,021 行，`PluginEditor.cpp` 中多处（`hasActiveVirtuPet()`、托盘收起、全屏隐藏、最小化）按单宠模型假设编写；且 Windows 上无框透明桌宠走 `WS_EX_LAYERED + UpdateLayeredWindow` 纯 CPU 提交。
   - 拷打问题：请核查 `PluginEditor.cpp` 浮窗机制——若实现「4 宠乐队 + 3 件音频家具 + 微缩舞台」，采用 **4 个独立 `WS_EX_LAYERED` 透明窗口** 还是改造成 **单个任务栏宽幅透明舞台窗口（`PetStageWindow`）统一承载多宠与家具**？两者在 Win11 点击穿透（局部镂空 `hitTestDesktopPixel`）、跨模块抬头跳台（`LandingSurface`）、CPU/GDI 提交开销及现有 11K 行代码迁移风险上谁更优？

3. **【像素美术产能与工期现实】「16 物种 × 3 分支进化 + 120 饰品 + 30 家具 + 6 舞台」是不是画得太大的饼？**
   - 现状：团队是单人总经理 + AI 自动化流水线，且宪章美学对「硬边、无抗锯齿灰边、高饱和、不廉价」要求极严。16 物种 × 3 进化分支 = 48 套独立动画图集，即使有脚本辅助，锚点校准与视觉品控也可能成为致命瓶颈。
   - 拷打问题：请从工程与交付 ROI 出发，狠狠砍出一刀——v4.0.0 首发 DLC 的**最小高转化爆款资产包（MVP Scope）**究竟应定为多少原创物种、多少进化/变体（是否应优先用「共享骨架 + 部件叠加 + 色板变体」替代 48 套手画图集）、多少饰品与家具？怎样在 **4–6 周研发周期内** 既保证「商店页一眼物超所值」又不跳票？

4. **【音频自激死循环隐患】Standalone 下「可选 8-bit 宠物音效」是否会导致 WASAPI Loopback / ScreenCaptureKit 回环自激？**
   - 现状：`Y2KStandaloneApp.cpp` 刻意避免在主线程初始化 JUCE `AudioDeviceManager` 输出流，且绝大多数用户运行在 Windows WASAPI Loopback / macOS ScreenCaptureKit 系统音频采集模式下。
   - 拷打问题：请核查 `WasapiLoopbackCapture` 与 `MacDesktopAudioCapture` 源码——如果宠物互动向系统默认声卡播 8-bit 音效，声音立刻会被 Y2K Meter 自身回环采回，引发「发声 → 仪表跳动 → 宠物以为音乐响了继续狂跳发声」的正反馈自激并污染 DAW/听歌体验！我们在 v4.0.0 是应该**果断砍掉运行时主动发声（只保留视觉反馈 + 离线 MV 可选混音，或仅给 DLC 做可下载独立音效包）**，还是存在零自激、零启动延迟的跨平台工程解法（如 Windows 进程排除回环 / 仅在静音门限下暂停采样）？

5. **【转化漏斗与产品入口错位】入库 9,318 → 启动 929，重仓宠物 DLC 如何解决「首次启动 30 秒钩子」而不激怒专业仪表老用户？**
   - 现状：目前默认布局刻意排除了 VirtuPet（`PluginEditor.cpp` 明确注释 `zero VirtuPet`），新用户打开软件看到的是硬核音频仪表，甚至老外玩家 `kitt` 吐槽「UI/UX 难找功能」。如果把所有精力砸在深藏菜单里的宠物系统，新用户可能压根没见过宠物就关软件了。
   - 拷打问题：请结合 `PluginEditor.cpp` 现有布局预设、新手引导与工具栏架构，给出一个不打扰专业音频用户、又能让新用户在启动 30 秒内直接体验到 VirtuPet 2.0 魅力（并自然触达衣橱试穿与 DLC 入口）的最小侵入式入口方案与分阶段里程碑拆解。
