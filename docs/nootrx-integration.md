# NootRX 合并进度与验证

当前分支提供实验性 Navi 21、22、23 支持。Darwin 25 还可尝试 Navi 21 与 23 双独显，或在 Vega APU 共存时只启用一张 Navi 独显。默认只对单独使用的 Vega APU 启用补丁。以上改动仅通过离线验证。

## 启用条件

Lilu 执行设备关闭策略后，NootedRed 按 PCI 对象登记 GPU，并对照设备树中仍活跃的 AMD 显示设备。若同一 PCI 桥下有设备漏报、枚举失效或设备列表不一致，插件跳过 GPU 补丁。

| 拓扑 | 行为 |
|---|---|
| 仅有受支持的 Vega APU | 走 X5000 和原有 Vega framebuffer 补丁。保留原有启动参数。 |
| 仅有 Navi 21 | 加入 `-NRedNavi` 后允许在 Darwin 20–25 尝试 X6000 和 X6800HWLibs。 |
| 仅有 Navi 22 或 23 | 加入 `-NRedNavi` 后允许在 Darwin 21–25 尝试 X6000 和 X6810HWLibs。 |
| Vega APU 与一张受支持的 Navi | Darwin 25 加入 `-NRedNavi` 后只启用 Navi。Vega 不注入驱动，也不获得本插件提供的加速。连接到 Vega 的内屏或端口可能没有输出。 |
| 一张 Navi 21 和一张 Navi 23 | Darwin 25 加入 `-NRedNavi` 后分别使用 X6800HWLibs 和 X6810HWLibs。 |
| 其他多卡组合 | 跳过补丁。包括同系列双卡、Navi 22 与另一张独显、三张及以上 AMD 显卡。 |
| 没有 AMD 显卡、型号未知或设备类型与枚举位置不符 | 跳过补丁。 |

`-NRedNavi` 也会选中列表内已有原生支持的型号。移除此参数可关闭 Navi 驱动注入和设备适配。视频恢复由 `-NRedVideoFix` 单独控制。不要同时加载独立 NootRX，两者会修改相同的驱动映像。使用 `-NRedNoAccel` 时，Navi 只注入 framebuffer 匹配项，跳过加速器和 HWServices、HWLibs 补丁。

## 驱动边界

- `ASICProfile.hpp` 保存硬件能力。部分 Navi 23 设备 ID 配合 PCI 修订号 `0xDF` 时按 Navi 22 处理。Vega 的 UMA、显示和 VCN2 设备列表保持独立。
- `GPUContext.hpp` 按设备持有 PCI 引用、BAR5 映射、修订号和显存偏移。Navi 不读取 Vega 的 UMA 偏移。
- `NRed.cpp` 统一注册 X6000 映像。HWServices 按 PCI 对象选择 HWLibs。两个 HWLibs 各自保存原始回调、PSP 容量和固件类型。X6000 视频上下文仅对已选设备 ID 返回兼容型号。Navi 22 的芯片分类补丁会影响共享的 X6000 映像，因此不能与另一张独显同时启用。
- `FramebufferCaps.hpp` 核对 X6000Framebuffer 的能力查询调用、表地址和字段布局。查询时同时匹配家族、设备 ID、硬件修订号、扩展修订号和 PCI 修订号。未命中时调用驱动原函数。查询布局无法识别时，仅单张 AMD 显卡允许沿用原来的首表项替换方式，多卡拒绝修改该表。
- 插件仅在启动时枚举 GPU，不支持显卡热插拔。AGDP 的 board-id 调整仍作用于整个策略驱动。
- `Navi/PatchPlan.hpp` 校验 HWLibs 补丁位置、PSP 缓冲区容量和固件复制指令。写入前再次核对原始字节。若校验失败，日志会指出失败的映像或 PSP 步骤。其他已处理的驱动映像不会自动回滚。
- Navi 仅复用 VCN2 的队列和命令帧校验。Vega 的引擎桥接、解码保活、MMHub 故障清理、Metal、OpenGL、背光和音频补丁均不用于 Navi。尚未移植 NootRX 的用户态视频补丁。

## Navi 视频恢复

此项修复针对视频队列超时后旧帧反复触发 GPU 复位的问题。首次挂起和 VCNU 页错误的原因仍待实机确认。

Darwin 23–25 上，已有原生 X6000 加速的显卡可单独使用 `-NRedVideoFix`。需要本分支提供驱动匹配或固件适配的显卡同时使用 `-NRedNavi`。两种方式都遵守上表的拓扑限制。`-NRedNoAccel` 会关闭 Navi 视频恢复。不要同时加载独立的 `NaviVCNFix.kext`，两者会修改相同的虚表槽位。

| 显卡 | 驱动布局 | 实例 |
|---|---|---|
| Navi 21 | Navi21Hardware 和 X6800HWLibs | 分别检查 VCN0 和 VCN1 |
| Navi 22、23 | Navi23Hardware 和 X6810HWLibs | 仅检查 VCN0 |

只处理解码、编码和低延迟编码分开的三队列布局。每次恢复前核对 PCI 对象、引擎归属、通道、环和 HWLibs 回调。统一队列或布局不符时沿用驱动原路径。

- 复位从触发环开始，覆盖同一引擎的活跃队列。只重启已停止且仍有用户的队列。失败时清空返回掩码。`-NRedNoVCNResetFix` 关闭此项。
- 对跳过 IB 或 IB 长度为零的提交，保留原命令模板并补交 fence。联合复位成功后，五秒内仅对参与复位且带回放标记的通道跳过旧 IB。再次复位、休眠或释放引擎时清除窗口。`-NRedNoVCNFenceReplay` 关闭此项。
- 在对应显卡的 PCI 节点查看 `NRedVCNResetFix` 和 `NRedVCNFenceReplayFix`。`1` 表示已安装钩子，`0` 表示单项关闭，`0xFFFFFFFF` 表示安装失败。运行时仍需通过布局检查。`NRedVCNReplayFlagVerified` 为 1 时允许联合复位后的限时回放处理。实际触发可查看 `NRedVCNResetGroupCount`、`NRedVCNResetFailed`、`NRedVCNFenceReplayCount` 和 `NRedVCNFenceReplayFail`。

## 可复现检查

在已初始化项目子模块的 macOS 工作树中运行以下命令。

```sh
python3 tools/test_gpu_registry.py
python3 tools/test_vcn_native_load.py
python3 tools/test_navi_vcn.py
python3 tools/test_navi.py
python3 tools/test_navi_patch_plan.py
python3 tools/test_pattern_fallback.py
xcodebuild -configuration Debug -arch x86_64 build
```

`test_gpu_registry.py` 用模拟设备检查双卡顺序、PCI 匹配、MMIO、HWServices 分发和固件缓冲区隔离。`test_pattern_fallback.py` 检查符号缺失时的模式搜索。

`test_navi_vcn.py` 模拟多引擎复位、故障恢复、回放隔离和生命周期。使用 `--native 23 <Sonoma-KDK根目录> --native 24 <Sequoia-KDK根目录> --native 25 /` 可额外读取三个系统的 X6000 和两套 HWLibs。已离线核对 23J631、24H241 和 25G450。23J631 的 HWLibs 缺少局部符号，离线测试通过唯一指令序列定位回调，实际槽位仍需在运行时核验。

在装有 Darwin 25 x86_64 AMD 驱动的系统上，运行 `python3 tools/test_navi_patch_plan.py --native`。该命令读取本机驱动，在内存副本中验证 X6000 视频信息入口、framebuffer 能力查询、两套 HWLibs 和四段 PSP 启动固件。测试模拟 Lilu 路由，不加载 kext。

## 待完成的实机验收

- 在 RX 6600 XT 上用 UU 远程对比启用前后的编码行为。记录首次超时、后续复位间隔、视频是否恢复及 PCI 计数变化。分别检查解码、编码和低延迟编码，复测睡眠唤醒后的首次提交。
- 纯 Vega 和未加 `-NRedNavi` 的原生独显分别检查启动、显示、加速和睡眠唤醒。
- Vega 与 Navi 共存时检查独显输出、Vega 补丁未启用，以及内屏实际连接的 GPU。
- 双独显检查两套 HWLibs 的实际绑定、各卡独立输出、并发视频负载和多次唤醒。交换 PCI 插槽后重复检查。

## 来源

设备匹配、寄存器设置、固件和驱动适配逻辑来自 [ChefKissInc/NootRX 3502570](https://github.com/ChefKissInc/NootRX/tree/350257011423b33b22a35751f489975e3a614f30)，按 NootedRed 的设备管理、CAIL 接口和补丁框架改写。该版本的源码采用 [Thou Shalt Not Profit License 1.5](../LICENSE)。AMD 固件保留[原版权声明](../NootedRed/Firmware/LICENSE)，内容相同的文件复用 Vega 目录中的副本。
