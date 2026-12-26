# NootRX 合并进度与验证

当前分支提供单张 AMD 显卡的实验性 Navi 路径。默认只启用原有 Vega APU 路径。尚未完成 Navi 实机启动、显示输出、硬件加速和睡眠唤醒验证。

## 启用条件

Lilu 执行设备关闭策略后，NootedRed 按 PCI 设备对象登记 GPU。下表中的数量只统计仍在枚举结果中的 AMD 显示设备。

| 拓扑 | 行为 |
|---|---|
| 仅有受支持的 Vega APU | 走 X5000 和原有 Vega framebuffer 补丁。保留原有启动参数。 |
| 仅有 Navi 21 | 加入 `-NRedNavi` 后允许在 Darwin 20–25 尝试 X6000 和 X6800HWLibs。 |
| 仅有 Navi 22 或 23 | 加入 `-NRedNavi` 后允许在 Darwin 21–25 尝试 X6000 和 X6810HWLibs。 |
| Vega 与另一张 AMD 显卡共存，或多张 AMD 独显 | 不注入驱动匹配项，不安装 Vega 或 Navi 的映像补丁。Vega 也不会获得本插件提供的加速。 |
| 没有 AMD 显卡、型号未知或设备类型与枚举位置不符 | 跳过补丁。 |

`-NRedNavi` 也会选中列表内已有原生支持的型号。移除此参数即可关闭 Navi 路径。不要同时加载独立 NootRX，两者会修改相同的驱动映像。使用 `-NRedNoAccel` 时，Navi 只注入 framebuffer 匹配项，跳过加速器和 HWServices、HWLibs 补丁。

## 驱动边界

- `ASICProfile.hpp` 保存硬件能力。部分 Navi 23 设备 ID 配合 PCI 修订号 `0xDF` 时按 Navi 22 处理。Vega 的 UMA、显示和 VCN2 设备列表保持独立。
- `GPUContext.hpp` 按设备持有 PCI 引用、BAR5 映射、修订号和显存偏移。Navi 不读取 Vega 的 UMA 偏移。
- `NRed.cpp` 统一注册 X6000 映像，按拓扑选择回调。两条路径仍会修改同一份 X6000Framebuffer 能力表，因此暂不支持多张 AMD 显卡同时启用。启动后插入的 GPU 不在本次枚举范围内。
- `Navi/PatchPlan.hpp` 校验 HWLibs 补丁位置、PSP 缓冲区容量和固件复制指令。写入前再次核对原始字节。若校验失败，日志会指出失败的映像或 PSP 步骤。其他已处理的驱动映像不会自动回滚。
- VCN3 目前接入固件选择。Vega 的 VCN2 恢复、Metal、OpenGL、背光和音频补丁均不用于 Navi。尚未移植 NootRX 的用户态视频补丁。

## 可复现检查

在已初始化项目子模块的 macOS 工作树中运行以下命令。

```sh
python3 tools/test_gpu_registry.py
python3 tools/test_vcn_native_load.py
python3 tools/test_navi.py
python3 tools/test_navi_patch_plan.py
xcodebuild -configuration Debug -arch x86_64 build
```

在装有 Darwin 25 x86_64 AMD 驱动的系统上，运行 `python3 tools/test_navi_patch_plan.py --native`。该命令读取本机驱动，在内存副本中验证 X6000、framebuffer、两套 HWLibs 和四段 PSP 启动固件。它不加载 kext，也不验证实际 GPU 行为。

## 来源

设备匹配、寄存器设置、固件和驱动适配逻辑来自 [ChefKissInc/NootRX 3502570](https://github.com/ChefKissInc/NootRX/tree/350257011423b33b22a35751f489975e3a614f30)，按 NootedRed 的设备管理、CAIL 接口和补丁框架改写。该版本的源码采用 [Thou Shalt Not Profit License 1.5](../LICENSE)。AMD 固件保留[原版权声明](../NootedRed/Firmware/LICENSE)，内容相同的文件复用 Vega 目录中的副本。
