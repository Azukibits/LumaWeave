# ALGORITHM

## 分块与边缘重建

开发版中，FAST 采用 [4×8 线程组](../shaders/tiles.hlsl)，BASE 使用[参考实现](../shaders/reference.hlsl)。[EDGE](../shaders/packed.hlsl) 以 8×16 线程组共享采样，按颜色通道筛选残差任务。每组最多 384 项。高跨度快速排除条件依赖当前权重、输入格式和 8 位量化。更改任一条件后须重新做全帧及有符号帧差比较。

[实验基线](../benchmarks/edge/baseline.hlsl)只用于内核对照。应用的[兼容 EDGE](../shaders/edge.hlsl)用于无法启用优化实现时的回退。详见[论文第 12 节](PAPER.md)。

默认单帧处理。空间插值和历史匹配公式见 [论文](PAPER.md)。

## 0.2.1

0.2.1 的单帧动态轮廓调整方向插值权重与锐化增益。实验模式 5C 对轴向外圈匹配增加半像素预测否决。详见论文第 7、11 节。
