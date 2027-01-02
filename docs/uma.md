# 动态 UMA

`-NRedUMA` 为受支持的 APU 把客户端纹理预算接到 IOAcceleratorFamily2 的系统内存驻留预算。Metal 属性补丁通过核验后，`hasUnifiedMemory` 和 `isLowPower` 为 `true`，`recommendedMaxWorkingSetSize` 报告原生系统内存预算。内核只标记 NootedRed 接管的核显，未标记设备使用原生属性判断。

X5000 用 BIOS 预留显存容量初始化 Metal 命令缓冲区的分段阈值。补丁保留这个阈值和原生显存配置，三个公开属性在共享缓存的进程私有代码页内更新。BIOS 预留区由驱动管理，IORegistry 的 `VRAM,totalMB` 报告其容量。固件、光标和固定地址扫描输出沿用原生分配路径。

在内核侧，补丁对受管核显关闭独显的可复用显存孤儿池标志，使释放后的空闲显存立即归还 `AMDHWMemory`，在途显存按非复用退休队列在围栏完成后即时回收，避免 `fOrphanedVidMemoryPool` 长时间囤积碎片化显存。同时，补丁在首次准备尚未分配物理显存的可回退资源（包括 `BatchPrepareMappings` 批处理路径与 `IOAccelCommandQueue::coalesceSegment` 段合并提交路径）时按 `256 MiB` 窗口抽屉水位与最高 `256 MiB` 扫描输出保留垫做前置分流：当剩余预留显存足以在单个 `256 MiB` 窗口内容纳请求并保留扫描输出安全垫时，继续使用 BIOS 预留显存；否则在触发 `allocPhysical` 窗口探测报错与换页抖动前直接调用原生 `fallback()` 落入 GART 系统内存。`IOSurface::isDisplayable()` 扫描输出缓冲、在途共享存储和不可回退资源由原生 `canFallback` 位与活跃引用计数保护，始终留在物理预留显存内。完整根因分析、水位公式与实机对照见 [分层放置与孤儿池抑制分析报告](uma-tiered-placement-rca.md)。

`maxBufferLength` 由 Apple 的单资源上限和 X5000 Metal 驱动的 3.5 GiB 上限共同决定。当前 2 GiB BIOS 预留的测试机报告 1.5 GiB。`currentAllocatedSize` 来自本进程的 Metal 资源分配计数，新的查询进程通常显示 0。分配、映射、换页、回收及计数由 Apple 驱动负责。

## 驱动准入

PCI ID 来自项目的 ASIC 配置表，包含 `0x15D8`、`0x15DD`、`0x15E7`、`0x1636`、`0x1638` 和 `0x164C`。GC 9.2 和 Renoir-E 沿用 X5000 的资源 ABI。在 macOS 14、15、26 上，内核补丁器从已加载映像解析符号，匹配完整的 `get_config` 函数和系统预算访问函数，并核对 X5000 虚表绑定。`get_config` 的匹配仅掩去直接调用和 RIP 相对常量引用的位移。驱动 UUID 或函数加载位置变化时，只要上述检查通过，即可启用 UMA。预算只应用于 NootedRed 选中的核显。

| 系统参考构建 | 二进制 ABI 核验 | 原驱动实机基线 | 启用 UMA 实机验收 |
| --- | --- | --- | --- |
| macOS 14 `23J631` | 通过 KDK 二进制 | 待测 | 待测 |
| macOS 15 `24H241` | 通过 KDK 二进制 | 待测 | 待测 |
| macOS 26 `25G342` | 通过本机 KernelCollection | `0x1638` 通过，预留 4 GiB | `0x1638` 修订 `0xC5` 在预留 2 GiB 下通过 Metal 属性、GPU 读回、并发回收和硬件编解码检查 |

| `NRedUMAState` | 含义 |
| --- | --- |
| 无 | 未请求 UMA，或加速驱动尚未加载 |
| `1` | 等待另一个驱动映像 |
| `2` | 系统或设备不在支持范围内 |
| `3` | 驱动符号、完整函数或虚表 ABI 核验失败 |
| `4` | 函数路由失败 |
| `5` | 路由已安装 |

加速器节点上的 `NRedUMATextureBudgetBytes` 表示补丁提交给 IOAccelerator 客户端的纹理预算。`NRedUMAMetalApplied=1` 表示至少有一个进程的三个 Metal 属性函数已通过核验并安装。启用前后分别记录原生 `PerformanceStatistics` 的 `inUseSysMemoryBytes`、`gartUsedBytes`、`inUseVidMemoryBytes`、`vramFreeBytes` 和 `recoveryCount`。移除 `-NRedUMA` 并重启即可使用原驱动设备配置。

## 实机验证

在 macOS 26.7.3 `25G342`、`0x1638` 上，原驱动报告专用显存 4 GiB、纹理预算约 3.92 GiB、系统内存预算 11 GiB。Metal Shared Buffer、Private Buffer、Private Texture、OpenGL 纹理和 IOSurface 各自持有 4.25 GiB 资源并完成 GPU 读回。测试观察到系统内存用量增长，释放后回落。Metal Shared Buffer 在低负载下已直接使用系统内存。其余各组在高负载下使用原生系统内存后备。

在同一台机器上启用首版补丁时，PCI 修订为 `0xC5`，驱动报告预留显存 2 GiB。五组各 4.25 GiB 的分配、GPU 读回与释放再次通过。并发的两个 Metal 进程各持有 2.25 GiB 资源。驱动计入的系统内存用量在两者同时持有时为 4.62 GiB，强制结束第一个进程后降至 2.39 GiB，第二个进程释放并退出后降至约 122 MiB。H.264 和 HEVC 硬件编解码通过。部分 `gartUsedBytes` 样本为负值，因此不能据此量化 GART 驻留量。两次启动的预留容量不同，尚无同一 BIOS 配置下的对照结果。

首版把 11 GiB 系统预算写入 Metal 的专用显存报告，实际纹理预算仍约 1.92 GiB。预算字段修正版写入 `IOAccelDeviceConfigData` 的纹理预算槽 `0x08`。直接开启 Apple 的通用 UMA 初始化会让 X5000 得到零分段阈值。本机探针在这组配置下触发了 SDMA 命令缓冲区读取故障和 GPU 恢复，这个方案已撤回。新的属性补丁保留 `_videoRam` 和 `_segmentByteThreshold`，并以完整指令与 ivar 布局匹配三个查询函数。

预算字段修正版的实机记录对应 NootedRed UUID `43A26DE6-0068-3EE6-97FA-D94D6D83D956`、X5000 UUID `E27EFB64-DE35-3CE5-B3AB-A32218B495D3` 和 IOAcceleratorFamily2 UUID `6C4A16B1-66DC-3A8B-9F0B-D3E027B16EB1`。Metal 纹理预算和系统内存预算均为 11 GiB，专用显存与建议工作集均为 2 GiB。五组各 4.25 GiB 的资源通过 GPU 读回。持有资源期间，系统内存计数比每组起点增加 2.77 至 4.25 GiB，释放后回落。两个进程各持有 2.25 GiB 时，系统内存计数为 4.67 GiB，一个进程被强制结束后降至 2.39 GiB，另一个正常释放并退出后降至约 131 MiB。全程 GPU 恢复计数为 0，H.264 和 HEVC 硬件编码、解码通过。部分 `gartUsedBytes` 样本仍为负值。尚无同配置的关闭对照、内存压力与睡眠唤醒结果。

属性补丁通过 macOS 14、15、26 的真实共享缓存和内核驱动离线核验。在 `25G342` 上加载 NootedRed UUID `3B202541-106A-3BF2-A746-01D8A0EB9CE7` 后，Swift 查询显示 Renoir 的 `hasUnifiedMemory` 和 `isLowPower` 均为 `true`，建议工作集为 11 GiB。RTX 3060 仍报告两个 `false` 和约 4.26 GiB 建议工作集。X5000 与 IOAcceleratorFamily2 UUID 同预算字段修正版。Renoir 的原生命令缓冲区分段阈值仍为 2 GiB。

五组各 4.25 GiB 的资源通过 GPU 写入、读回与释放。持有资源时，系统内存计数比各组起点增加 2.87 至 4.25 GiB，释放后回落。1.5 GiB 单缓冲区通过 GPU 写入与读回。4.25 GiB Shared Buffer 测试的 `currentAllocatedSize` 从 0 增至约 4.25 GiB，释放后降至约 0.52 MiB。两个进程各持有 2.25 GiB 时，系统内存计数为 4.72 GiB，一个进程被强制结束后降至 2.45 GiB，另一个正常释放并退出后降至约 194 MiB。H.264 和 HEVC 硬件编解码通过，系统报告 Renoir 连接了一台显示器。GPU 恢复计数为 0，本次启动无 GPU 重启报告。同一 BIOS 配置的关闭对照、内存压力、睡眠唤醒与显示输出专项仍待验证。

以下命令严格核对 Metal 的 UMA 标志、建议工作集、物理预留容量和命令缓冲区分段阈值，再验证资源读回。Shared Buffer 和 Private Buffer 还核对分配计数随资源持有而增长、释放后回落。把 `4352` 换成略高于该机器 BIOS 预留显存的 MiB 值，并按 64 MiB 对齐。去掉 `--require-uma` 后可以采集同一 BIOS 配置下的基线。

```sh
xcrun clang++ -std=c++17 -fobjc-arc -framework Foundation -framework Metal \
  -framework OpenGL -framework IOKit -framework IOSurface \
  tools/test_uma_live.mm -o /tmp/test-uma-live
for mode in shared private texture gl iosurface; do
  /tmp/test-uma-live "$mode" 4352 --require-uma || break
done
```

每个 PCI ID 和关键硬件修订需在三代系统分别核对冷启动、显存与系统内存计数、读回、释放和进程退出，并验证并发图形任务、内存压力、睡眠唤醒、显示输出及硬件视频路径。`tools/test_uma_profiles.py --drivers DARWIN X5000 IOACCELERATOR` 核验内核驱动，`tools/test_cache_section_live.py --uma-only --major DARWIN --cache CACHE_DIR` 只读核验参考共享缓存。
