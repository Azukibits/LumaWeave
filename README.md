# 织光 Live · LumaWeave

在 Windows 桌面上实时放大窗口。建议使用 SDR 显示器，将目标设为 2560×1440 窗口，在 3840×2160 桌面上按原比例输出。软件不改系统分辨率和目标窗口尺寸。

[下载稳定版 0.2.1](https://github.com/Azukibits/LumaWeave/releases/tag/v0.2.1) · [下载预览版 RC3](https://github.com/Azukibits/LumaWeave/releases/tag/v0.3.0-rc.3) · [技术论文](docs/PAPER.md) · [合成实验与复核](benchmarks/edge/) · [更新记录](CHANGELOG.md)

**目前的下载包不含下文的 EDGE 更新。** 本页介绍 main 分支的开发版，需要从源码构建。稳定版默认使用人物细节，RC3 可选「纹理重建 · 1.5×（测试）」。

## 开发版怎么用

退出旧版，打开 LumaLive.exe，确认目标窗口，点击「启动并切回游戏」。默认跟随输入，不限帧。按 **Ctrl + Alt + F7** 查看实际模式与提交速率，按 **Ctrl + Alt + F8** 停止。详见[使用说明](live/使用说明.txt)。

| 模式 | 适用场景 |
|---|---|
| 轻量纹理 FAST | 默认选项。显卡接近满载时建议保留 |
| 基础重建 BASE | 在 1.5 倍放大时对照纹理细节 |
| 边缘重建 EDGE | 尝试重建细线和轮廓。负载随画面变化，仍可能掉帧 |
| 人物细节 · 动态轮廓 | 其他放大倍率的单帧重建 |
| 5C 时域重建 | 实验性历史匹配，快速运动和遮挡可能产生拖影 |

分块重建需要设备与输出尺寸支持。性能监测中的 STD 表示未使用上述三条分块路径。同尺寸输入使用轻锐化。独占全屏、HDR 和受保护窗口不保证兼容。

## 这次改了什么

修复只有一帧的静态窗口一直等待重绘的问题。目标失焦或前台窗口暂时为空时，暂停处理并恢复系统指针。EDGE 复用邻域采样，只给符合条件的颜色通道分配残差计算。

在 RTX 4070 SUPER 上，比较两种 EDGE 实现。144 对静态图、32 对运动帧的 4K 输出逐字节相同，24 对相邻帧差分相同。七类常规合成图的单次 GPU 调度耗时中位降幅为 **2.88% 至 9.71%**。

![七类合成输入的调度时间降幅](docs/edge.svg)

在双进程合成负载中，12 个场景共 48 轮，按帧号配对后，源 GPU 相邻完成间隔平均值的差值中位数为 −0.058 ms。显示记录只覆盖部分提交。尚不能确认整卡节电、实际游戏帧率改善或输入延迟下降。首次使用新内核仍可能出现停顿。

[实验方法、区间和反例](docs/PAPER.md) · [逐样本数据](benchmarks/edge/) · [着色器](shaders/packed.hlsl)

## 构建与验证

使用 Windows x64、CMake 3.21 或更新版、Ninja、支持 C++20 的 MinGW-w64 和 Windows SDK。将 g++、fxc、dxc 加入 PATH。统计脚本需要 Python 与 NumPy。

~~~powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
python tests/check_edge.py
~~~

生成的程序为 `build/LumaLive.exe`。在主屏为 3840×2160 SDR 的交互桌面上，运行 `python tests/check_live.py` 检查 21 项功能。测试会创建自己的合成窗口。运行 `python benchmarks/edge/replay.py --out build/edge-run` 可在新目录重测离屏结果。

## 历史版本

### RC3 · 纹理重建

1.5 倍纹理重建改用固定纹理偏移和 4×8 线程组。手动停止后，面板显示本次运行的最大通知间隔、提交间隔、等槽时间和超过 20 ms 的提交间隔计数。

RTX 4070 SUPER，2560×1440 → 3840×2160。88 组合成输入与 RC2 的 RGBA8 输出逐字节一致。间隔提交测试中，重建平均耗时从 0.1612 降到 0.1482 ms（约 8%）。未测游戏帧率、整卡占用或输入延迟的变化。

![RC3 与 RC2 的配对时间差](docs/rc3.svg)

[RC3 数据](benchmarks/rc3/) · [RC2 离屏数据](benchmarks/rc2/offscreen.csv) · [RC2 窗口数据](benchmarks/rc2/window.csv)

运行 `python tests/check_rc3.py` 和 `python tests/check_rc2.py` 复算历史对照。

### 0.2.1 · 动态轮廓

32 组模拟样本每帧水平移动一个像素。相对上一正式版，时间误差降低，弧线和斜边的单帧误差有所增加。

![单帧和时间误差相对变化](docs/contour021.svg)

[模拟脚本](benchmarks/contour021.py) · [原始数据](benchmarks/contour021.csv)
