# macOS 显示与视频修复范围

显示和视频修复覆盖 macOS 14（Darwin 23）、macOS 15（Darwin 24）和 macOS 26（Darwin 25）。显示路径支持 NRed 的六个 Vega APU PCI ID。视频路径按 VCN 硬件代际选择。

`-NRedDisplayFix` 启用原生 RB+ 双源混合。X5000 在设备 ID、原始修订值和物理拓扑匹配时，将硬件信息返回副本中的修订值设为 `0x27`。Metal 与 OpenGL 使用各自的 Vega 初始化函数计算总 CU。Metal 通过 VPF 定位共享缓存中的完整函数并校验常量引用，OpenGL 通过 VPF 扫描当前已验证页，核对完整补丁块和相对引用。

三个系统共用共享缓存解析及写入事务。FVRC 根据当前映像的相对布局查询位置，再核对内核报告的共享对象。每次复用地址都重新核验当前映射中的函数和引用。

Darwin 23–25 的 OpenGL 参考指令已通过离线重放。Metal 在 Darwin 23–25 的模拟布局通过解析回归。当前实机缓存样本来自 macOS 26.7.3（25G342）。三代系统仍需分别验证 GPU 渲染、Weather 和 WindowServer。
