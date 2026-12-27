# 织光 Live 0.3.0 RC3

[下载测试版](https://github.com/Azukibits/LumaWeave/releases/tag/v0.3.0-rc.3) · [论文](docs/PAPER.md)

下载 LumaLive.exe，退出旧版后运行。4K 桌面配合 2560×1440 游戏窗口，选择「纹理重建 · 1.5×（测试）」。按 Ctrl+Alt+F8 停止。

## 画质模式怎么选

- 纹理重建 · 1.5×（测试）适合 2560×1440 放大到 3840×2160。其他放大比例会回到人物细节路径。
- 人物细节 · 动态轮廓适合其他放大比例，也可用于对比战斗时的操作响应。
- 5C 时域重建（测试）适合尝试减轻移动时的细线闪烁。若转动镜头有拖影或卡顿，切回单帧模式。

## RC3 实测

1.5 倍纹理重建改用固定纹理偏移和 4×8 线程组。手动停止后，面板显示本次运行的最大通知间隔、提交间隔、等槽时间和超过 20 ms 的提交间隔计数。

RTX 4070 SUPER，2560×1440 → 3840×2160。88 组合成输入与 RC2 的 RGBA8 输出逐字节一致。间隔提交测试中，重建平均耗时从 0.1612 降到 0.1482 ms（约 8%）。未测游戏帧率、整卡占用或输入延迟的变化。

退出旧版后运行 LumaLive.exe，选择「纹理重建 · 1.5×（测试）」与「跟随输入 · 不限帧」。未自动识别时可手选窗口。

![配对时间差](docs/rc3.svg)

[合成数据](benchmarks/rc3/) · 运行 `python tests/check_rc3.py` 复算。

## RC2 历史对照

每个线程重建 3×3 像素，将重复的 216 次纹素引用合并为 52 次读取。输出宽高均为 24 的倍数且设备支持时启用分块路径。

48 组合成离屏测试中，RGBA8 输出与 RC1 逐字节一致。六对合成窗口测试中，GPU 绘制均值从 0.236 ms 降到 0.157 ms。游戏帧率和输入延迟仍待实测。

附件包括论文、离屏与窗口配对数据、程序和校验值。

[离屏数据](benchmarks/rc2/offscreen.csv) · [窗口数据](benchmarks/rc2/window.csv) · [更新记录](CHANGELOG.md)

## 稳定版资料

[下载织光 Live 0.2.1](https://github.com/Azukibits/LumaWeave/releases/download/v0.2.1/LumaLive.exe) · [使用说明](live/使用说明.txt) · [技术论文](docs/PAPER.md)

在 Windows 桌面上实时放大游戏窗口。把游戏设为 2560×1440 窗口，选择游戏并点击「启动并切回游戏」，在 4K 显示器上按原比例全屏输出。默认使用人物细节，帧率跟随输入。独占全屏、HDR 和受保护窗口不保证兼容。

按 Ctrl + Alt + F7 查看性能，F8 同组合键停止。LW 表示输出提交率，不能代替游戏帧率。

## 动态轮廓

启动游戏后，织光会尝试选中游戏窗口。确认目标，再点「启动并切回游戏」。手选优先。默认的「人物细节 · 动态轮廓」只使用当前帧。5C 时域重建供实验，额外占用显存和 GPU 时间。显卡接近满载时建议使用默认模式。

下图比较两个正式版的默认模式。32 组模拟样本每帧水平移动一个像素。时间误差降低，弧线和斜边的单帧误差有所增加。结果不代表游戏帧率或与 DLSS 的差距。

![单帧和时间误差相对变化](docs/contour021.svg)

[实验方法与区间估计](docs/PAPER.md) · [原始数据](benchmarks/contour021.csv) · [更新记录](CHANGELOG.md)

## 复现

运行 `python benchmarks/contour021.py` 重新生成 CSV 和图表。建议在干净的工作目录运行。

## 构建

使用 Windows x64、CMake、MinGW 和 Windows SDK，将 fxc、dxc 加入 PATH。离线仿真需要 Python 和 NumPy。

~~~powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
~~~
