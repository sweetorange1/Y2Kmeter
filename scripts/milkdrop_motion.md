# MilkDrop 预设的闪白和快速变色判定

内置预设在开发时通过 projectM 离屏采样。应用打开时只查 `MilkdropPresetTagTable.h`，不会在用户电脑上重跑测量或从 GPU 读回画面。内容相同的副本共用两个标记。改名、UTF-8 BOM 和 CRLF/LF 转换不改变这两个标记。原有 18 个风格位按文件名索引保留。

## 重新测量

在 Windows 的 x64 MSVC 开发者 PowerShell 中，从仓库根目录执行。每轮测量用新的输出目录。下面的命令使用随仓库提供的 projectM DLL 和纹理。无需声卡或音频文件。

```powershell
New-Item -ItemType Directory -Force build/motion
cl /nologo /std:c++17 /EHsc /utf-8 /O2 /I. /Ithird_party/projectm/include scripts/milkdrop_capture.cpp /Fobuild/motion/capture.obj /Febuild/motion/capture.exe user32.lib gdi32.lib opengl32.lib
cl /nologo /std:c++17 /EHsc /utf-8 /O2 /I. scripts/milkdrop_index.cpp /Fobuild/motion/index.obj /Febuild/motion/index.exe
build/motion/capture.exe build/motion/base 8 24 4 32
$controls = '0006','0008','0017','0023','0034','0037','0049','0052','0053','0128','1187','2225','6224'
build/motion/capture.exe build/motion/long 1 60 12 128 $controls
build/motion/capture.exe build/motion/transients 3 60 8 128 --transients $controls
build/motion/index.exe build/motion/compare.tsv - build/motion/base 24 4 build/motion/long 60 12 build/motion/transients 60 8
```

- 采集参数依次为输出目录、同批实例数、目标帧率、采集秒数、网格宽度。可追加 `--transients` 和文件名前缀列表。省略前缀时扫描全部内置文件。只在同一批源文件、参数和渲染环境下复用目录断点续跑。
- 先预热一秒对应的帧数。常规输入为固定种子的分频带数值测试向量，强弱突变输入用来检查音量阈值触发的效果。所有输入都只交给渲染器。每帧在 160 × 96 画面上记录 20 × 12 个区块的平均 RGB 和近白像素占比，每项一个字节，按帧和区块顺序写入 `.bin`。批次实测速率写入 `.fps`。加载失败会生成 `.failed`。
- 索引参数依次为报告路径、待审查的新头文件路径（`-` 只写报告），后接任意多组采集目录、目标帧率、采集秒数。同一内容可有多次实测，取各次通过重复性判定的标记并集。报告值 0、1、2、3 依次代表未标记、闪白、快速变色、双标。
- 扩充库时可在索引命令中加 `--reuse-existing`。仅复用内容与表内记录匹配的预设，报告标为 `reused`，采集轮数为 0。同名但内容变化的预设需要新采样。本次有效采样优先于旧标记。
- 报告中 `missing` 包含未采集和实际帧率低于 12 的样本。减小同批实例数后在新目录复测，给索引命令追加这一组。对于 `source` 先用单实例重试加载。仅在没有有效实测且有明确加载错误时，才会使用与未知自定义文件相同的代码估算。
- 缺少结果、内容哈希冲突、重复编号或风格表缺项时不生成头文件。复核报告后，将命令中的 `-` 换成新文件路径，核对风格位和标记变化，再更新 `source/ui/MilkdropPresetTagTable.h` 并运行 `Y2Kmeter_stage2_regression_test`。

## 如何理解标记

`milkdrop_motion.h` 分别分析亮度和色相。闪白需要多个区块向亮白方向跃升和回落。快速变色需要前后都有足够的色度、色相差达到 60°，且整体颜色也发生明显变化。分析会比较相邻帧和多个短时跨度，在 1.5 秒内寻找跨越至少约 0.4 秒的重复变化。单次切换、稳定的亮背景、小面积光点和同色明暗变化不应单独触发。

这是辅助筛选。实际画面会受输入、帧率、着色器、分辨率和随机初值影响。用同一份测量数据可以复算索引，重新渲染时应复核发生变化的样本。
