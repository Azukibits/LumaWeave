# LumaWeave 织光

[下载织光 Live 0.1](https://github.com/Azukibits/LumaWeave/releases/download/v0.1.0/LumaLive.exe) · [使用说明](live/使用说明.txt) · [技术论文](docs/PAPER.md)

在 Windows 桌面上实时放大游戏窗口。把游戏设为 2560×1440 窗口，选择游戏并点击「启动并切回游戏」，在 4K 显示器上按原比例全屏输出。默认使用人物细节，帧率跟随输入。独占全屏、HDR 和受保护窗口不保证兼容。

按 Ctrl + Alt + F7 查看性能，F8 同组合键停止。LW 表示输出提交率，不能代替游戏帧率。

## 构建

使用 Windows x64、CMake、MinGW 和 Windows SDK，将 fxc、dxc 加入 PATH。离线仿真需要 Python 和 NumPy。

~~~powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
~~~
