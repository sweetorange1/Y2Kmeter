# 标题与控件字体

主窗口、模块、弹窗和内置 Winamp 标题按显示内容选择字体。第三方皮肤的图像资源不参与字体替换。

| 文件 | 来源 | 用途 | 随附许可 |
| --- | --- | --- | --- |
| `Audiowide.ttf` | [Audiowide Regular](https://fonts.google.com/specimen/Audiowide) | 镜面冰银、液态水银的英文标题和按钮 | [OFL](Audiowide-OFL.txt) |
| `BarlowSemiCondensed.ttf` | [Barlow Semi Condensed SemiBold](https://fonts.google.com/specimen/Barlow+Semi+Condensed) | 月神桌面的英文标题 | [OFL](BarlowSemiCondensed-OFL.txt) |
| `Y2KMeterCondensed.ttf` | [ZCOOL QingKe HuangYou Regular](https://fonts.google.com/specimen/ZCOOL+QingKe+HuangYou) | 镜面冰银与液态水银的中文标题、按钮及菜单 | [黄油体](ZCOOLQingKeHuangYou-OFL.txt) · [补字](GlowSans-OFL.txt) |
| `Y2KMeterRound.ttf` | [Resource Han Rounded CN Medium 0.990](https://github.com/CyanoHao/Resource-Han-Rounded/releases/tag/v0.990) | 液态玻璃的中文标题、按钮及菜单 | [OFL](ResourceHanRounded-OFL.txt) |
| `Y2KMeterTech.ttf` | [未来荧黑 SC Extended Medium 0.93](https://github.com/welai/glow-sans/releases/tag/v0.93) | 霓虹赛博中文标题、按钮及菜单 | [OFL](GlowSans-OFL.txt) |

三款中文字体采用 SIL OFL 1.1 许可，已提取子集并重新命名。霓虹赛博以未来荧黑宽体为基础，在字框内将笔画向右倾斜约 9°。黄油体缺少的部分繁体字与标点由未来荧黑补足，按黄油体的窄字宽调整。所有中文子集都覆盖当前简繁中文界面文案中的汉字和基本拉丁字符。自定义名称包含未收录字符时整行使用原有语言字体。正文和通用坐标轴使用各风格的完整语言字体。

## 九款千禧主题

| 风格 | 中文标题、按钮和菜单 | 拉丁标题、铭牌和 VU 读数 |
| --- | --- | --- |
| 蓝莓 MD | 黄油体 | Audiowide |
| 午夜 VCD | 寒蝉点阵体 | VT323 |
| 海豚车机 | 未来荧黑斜体 | Orbitron |
| 涩谷大头贴 | 资源圆体 | 资源圆体 Medium 的拉丁字符 |
| B1 地下派对 | 黄油体 | Barlow Semi Condensed |
| 翻盖待机 | 寒蝉点阵体 | Silkscreen |
| 充气汽水 | 资源圆体 | Audiowide |
| 街拍 DV | 黄油体 | Inter |
| 极速改装 | 未来荧黑斜体 | Exo 2 |

中文正文使用 Noto Sans SC，午夜 VCD 和翻盖待机沿用寒蝉点阵体。中文界面的 FFT、BPM 等拉丁控件与仪表铭牌一致。午夜 VCD 的自定义字幕独立排版。涩谷大头贴的英文正文使用 Nunito，短标签和读数使用较粗的资源圆体 Medium。其他语言的本地化标签沿用语言包字体，显式指定的外部字体文件优先。切换配色不改变这套对应关系。

## 重新生成中文子集

将以下原始文件放在同一目录。使用 fontTools 4.65.0 在仓库根目录执行 `py scripts/build_chinese_display_fonts.py <字体目录>`。脚本验证上游文件的 SHA-256，读取简繁中文语言包，将生成结果写入 `ttf/skin`。正常编译使用随仓库提供的子集，无需安装字体。

- [Google Fonts](https://github.com/google/fonts/tree/main/ofl/zcoolqingkehuangyou) 的 `ZCOOLQingKeHuangYou-Regular.ttf` 1.000
- [资源圆体 0.990](https://github.com/CyanoHao/Resource-Han-Rounded/releases/tag/v0.990) 的 `RHR-CN-0.990.7z` 中的 `ResourceHanRoundedCN-Medium.ttf`
- [未来荧黑 0.93](https://github.com/welai/glow-sans/releases/tag/v0.93) 的 `GlowSansSC-Extended-v0.93.zip` 中的 `GlowSansSC-Extended-Medium.otf`

分发时保留原版权和授权文件。更新字库后，运行 `Y2Kmeter_title_tools_test` 检查简繁中文、英文混排和换肤缓存。

CRT 终端中文标题、按钮及菜单使用寒蝉点阵体。经典桌面继续使用 Silkscreen 与寒蝉点阵体。月神桌面中文标题使用 Noto Sans SC，液态玻璃英文标题使用 Nunito。
