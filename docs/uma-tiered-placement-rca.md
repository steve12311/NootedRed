# `-NRedUMA` 专用显存孤儿池囤积与分层 GART 前置分流根因分析与设计报告

本文记录 `-NRedUMA` 下专用预留显存（VRAM）孤儿池抑制与分层 GART 系统内存前置分流的问题排查、二进制逆向分析、架构设计与实机验收数据。功能总览及准入说明见 [动态 UMA](uma.md)。

- **日期**：2027-01-02
- **验证硬件平台**：Lenovo Yoga 14s ACH 2021（AMD Ryzen 7 5800H / Cezanne，PCI ID `1002:1638`，RID `0xC5`，32 GiB DDR4，BIOS 固定 2 GiB 预留显存且不可调，双 HiDPI 显示：内屏 `2880x1800 @ 90Hz` + 外接 Type-C DP `3840x2160 @ 60Hz` 30-bit）
- **系统环境**：macOS 26（Darwin 25，`AMDRadeonX5000` UUID `C2528642-CDE8-38B1-B36C-EF555AB6EB4D`）
- **验证构建**：`org.ChefKiss.NootedRed` UUID `D1C17AFD-BF43-3AE3-9C63-858F83708B6E`（`SHA-256: 1356e3aa1016b5089afaa2fdf7da26f0b74d3c2cab43a436aa4c3162c39a5619`）
- **改动文件**：`NootedRed/UMAProfiles.hpp`、`NootedRed/UMA.cpp`、`tools/test_uma_profiles.py`、`docs/uma.md`

---

## 1. 故障现象与核心结论

### 1.1 现象摘要
在固定 2 GiB BIOS 预留显存的 APU 上开启 `-NRedUMA` 并驱动双高分屏（内屏 2.8K HiDPI + 外接 4K HiDPI）时，尽管客户端可见的纹理/工作集预算已扩展至 11 GiB GART 系统内存，内核日志在启动至桌面及日常多窗口合成期间仍持续爆发数千条 `AMDRadeonX5000` 分配失败错误：

- 单次冷启动至桌面即记录 **`5,213` 条** `AMD ERROR! Failed to allocate size:...` 日志；
- `IOAccelerator` 的 `PerformanceStatistics` 显示桌面稳态剩余物理显存 `vramFreeBytes` 长期被压低至 **`12–148 MiB`**；
- 同时 `orphanedReusableVidMemoryBytes` 长期囤积 **`458–881 MiB`**（`758` 个已释放但未归还底层的孤儿显存块），而 `inUseSysMemoryBytes` 却几乎未被主动分流利用；
- 当 `WindowServer` 或应用申请大块缓冲（如 32–64 MiB 渲染目标 / `IOSurface`）时，连续触发底层驱逐与分配失败风暴，引发渲染围栏超时与桌面卡顿。

### 1.2 一句话根因结论
**`-NRedUMA` 原先仅放宽了客户端侧的纹理与工作集预算，但内核侧 `AMDRadeonX5000` 仍按独显策略运行：一方面启用 `fOrphanedVidMemoryPool`（`0x30000000`）长期囤积已释放的碎片化显存块，另一方面在资源首次准备时总是先向 `256 MiB` 分段物理显存池强行探测 `allocPhysical()`，直到物理显存被挤干、触发连续分配失败与驱逐抖动后才滞后回退至 GART 系统内存。**

### 1.3 修复结果
通过在 `UMA.cpp` 与 `UMAProfiles.hpp` 中实现**两段式通用内核分层放置（关闭独显孤儿池囤积 + 基于动态水位线的 GART 前置分流）**：
- `orphanedReusableVidMemoryBytes` 从 **`458–881 MiB`** 降至恒定 **`0 B`**；
- 双 HiDPI 桌面稳态空闲物理显存从 **`12–148 MiB`** 提升至 **`635–786 MiB`**；
- 单次启动及累计 **`8 GiB`** 全路径（Metal Private Buffer / Private Texture / Shared Buffer / `IOSurface` / OpenGL 纹理，含单次 **`2 GiB`** 驻留极限压测）实测全程 `AMD ERROR! Failed to allocate` 降至 **`0` 条**，`vramEvictionWaitTime = 0`，`recoveryCount = 0`。

---

## 2. 根因分析与排查过程

对本机 macOS 26 `AMDRadeonX5000` 与 `IOAcceleratorFamily2` 二进制的反汇编与实机对照，最终定位出三层依次递进的底层机制：

### 2.1 第一层：独显孤儿池囤积（`fOrphanedVidMemoryPool`）
`AMDRadeonX5000_AMDGraphicsAccelerator::populateAccelConfig(IOAccelConfig*)` 在初始化配置标志位时，会将 `0x30000000`（`OrphanPoolFlagsMask`，开启可复用显存孤儿池）置入 `IOAccelConfig`：
- 该策略面向大容量独显（如 8–16 GiB），通过缓存已释放显存块来省去后续重新分配的开销；
- 但在 512 MiB–2 GiB 固定预留显存的核显上，双高分屏帧缓冲与频繁尺寸变化的窗口纹理会导致孤儿池长期占用 **25%–45%** 的物理显存且高度碎片化，新申请的连续大块显存无法复用这些小碎片，直接触发分配失败。
- **验证**：在 `populateAccelConfig` 仅清除受管核显的 `OrphanPoolFlagsMask` 后，实机 `orphanedReusableVidMemoryBytes` 立即归零，稳态空闲显存跃升至 `780–1,026 MiB`，开机分配报错由 `5,213` 条降至 `1,060` 条（减少约 80%）。

### 2.2 第二层：`256 MiB` 分段窗口探测与滞后回退
剩余的 `1,060` 条分配报错来自 `AMDRadeonX5000_AMDAccelVidMemory::allocPhysical()` 的固定窗口探测机制：
- `AMDRadeonX5000` 将专用显存按 **`256 MiB`（`ApertureWindowBytes`）** 划分为多个物理窗口段（例如 2 GiB 为 8 个窗口，4 GiB 为 16 个窗口）；
- 即使总剩余物理显存 `vramFreeBytes` 仍有 `300–400 MiB`，只要分散在多个窗口段内，单个 `32–64 MiB` 的新资源在 `prepare()` / `batchMemoryMapPrepare()` 中仍会先强行进入 `allocPhysical()` 遍历窗口并打印 `AMD ERROR! Failed to allocate`，随后才在驱逐抖动之后回退到 `AMDAccelSysMemory`（GART）。
- **设计**：在 `AMDRadeonX5000_AMDAccelResource::prepare()` 与 `AMDRadeonX5000_AMDGraphicsAccelerator::batchMemoryMapPrepare()` 两个入口，对**首次准备（`prepareCount == 0`）、尚未分配物理显存（`vidMemAllocated == 0`）且可回退（`canFallback && !wired`）**的资源检查动态水位线；当剩余物理显存低于安全水位时，直接通过原生 `AMDRadeonX5000_AMDAccelResource::fallback()` 落入 GART 系统内存（`AMDAccelSysMemory`），彻底绕开无意义的 `allocPhysical()` 失败风暴。

### 2.3 第三层（实机首版对比发现）：`IOAccelCommandQueue::coalesceSegment` 与 `0xC79 & 0x02`
首版实机压测出现了一个极具价值的分叉现象：
- **OpenGL 路径（`test_uma_live gl 320`）**：空闲显存低于水位线时，320 MiB 纹理 **100%** 前置分流进入 GART（`inUseSysMemoryBytes +320.1 MiB`，`vramFreeBytes` 纹丝不动，零报错）；
- **Metal / `IOSurface` 路径**：同等水位线下仍优先占用物理显存。

对 `IOAcceleratorFamily2` 中所有访问 `accelerator + 0xC79` 的指令做全量审计后，锁定了精确的 1-bit 原因：
- `0xC79(%accelerator) & 0x02` 并非设备停用标志，而是 `IOAccelCommandQueue::coalesceSegment` 的**唯一写入位**；
- 每次 Metal 命令队列在合并命令段调用 `segmentResourceList->prepare()`（`BatchPrepare`）之前，都会先执行 `orb $0x2, 0xc79(%rax)` 置位该比特，并在提交结束后执行 `andl $0xfffffdff, 0xc78(%rax)` 清零；
- OpenGL（`AMDGFX9GLContext::process_ResourceList`）不经过 `coalesceSegment`，因此未受影响；而首版将 `0xC79 & 0x02` 误当作停用标志，恰好把所有 Metal 提交全部挡在了前置分流之外。

**修正**：
1. 用 `IOService::isInactive()` 替代 `0xC79 & 0x02` 判断加速器停用状态；
2. 补齐底层共享 `storage` 对象（`IOSurfaceDeviceCache` 场景）的在途计数保护 `readValue<UInt32>(storage, layout.resPrepareCount) == 0` 及标志位保护 `(flags0e & (ResourceCanFallbackFlag | ResourceWiredFlag)) == ResourceCanFallbackFlag`，确保同一批次内已绑定或正在使用的共享存储绝不会被中途重定向。
3. 经二进制确认：`IOAccelResource2::newResourceWithIOSurfaceDeviceCache` 在 `IOSurface::isDisplayable()` 为真时会主动清除 `0x0E(%storage) & 0x01`（`ResourceCanFallbackFlag`），因此所有物理显示扫描输出表面天然留在专用显存内；同时 `IOAccelResource2::fallback()` 在资源已预建 `fMemoryMap` 时会调用 `IOAccelMemory::redirectActiveMappings` → `AMDAccelMemoryMap::redirect` 原子重绑至新的 `AMDAccelSysMemory`（大小 `0x1A8` 字节，满足对齐字段写入）。

---

## 3. 通用分层放置方案与跨平台适配

本改动不绑定任何特定机型、显示器配置或固定的 2 GiB 显存容量：

### 3.1 动态显存水位公式（适配 512 MiB / 1 GiB / 2 GiB / 4 GiB+ 显存）
`UMAProfiles::requiredFreeVidMemory(dedicatedBytes, requestBytes)` 在运行时从加速器对象读取实际 BIOS 预留容量 `dedicatedBytes` 与当前空闲量 `freeBytes`：

```cpp
quarter     = dedicatedBytes / 4
reserve     = min(quarter, 256 MiB)
withReserve = reserve + requestBytes
windows     = ceil(dedicatedBytes / 256 MiB)
windowSafe  = windows * requestBytes
required    = max(withReserve, windowSafe)
overflow    = (freeBytes < required)
```

| BIOS 预留显存 | 扫描输出保留垫 `reserve` | `256 MiB` 分段数 `windows` | 行为特征 |
| :--- | :---: | :---: | :--- |
| `512 MiB` | `128 MiB` | `2` | 优先保障基础显示扫描输出，超出部分尽早平滑分流至 GART |
| `1 GiB` | `256 MiB` | `4` | 保留 `256 MiB` 显示安全垫，其余非扫描资源按需分流 |
| `2 GiB` | `256 MiB` | `8` | 充分利用专用显存，接近水位或大块碎片风险时提前无报错分流 |
| `4 GiB` | `256 MiB` | `16` | 保留垫封顶 `256 MiB`，前 ~`3.75 GiB` 仍可高效使用专用显存，高负载时平滑溢出 |

### 3.2 隔离性与 Fail-Closed 保护
- **仅作用于受管核显**：所有钩子均经 `ownsAccelerator()` 核验 `NRed::singleton().ownsIGPU(accelerator->getProvider())` 与 `AMDVega10GraphicsAccelerator` 虚表，并存的 AMD 独立显卡及未开启 `-NRedUMA` 的启动项零影响。
- **跨 Darwin 23–25 动态 ABI 解析**：`UMAProfiles::resolvePlacement()` 从已加载的 `AMDRadeonX5000` 与 `IOAcceleratorFamily2` 机器码中动态提取 12 项结构体偏移并执行跨函数交叉核验（含 `populateAccelConfig`、`batchMemoryMapPrepare`、`allocPhysical`、`totalFreeMemory`、`prepare`、`fallback`、`getStorageResource`、`matchForReuse`）；任一指令形态或偏移核验不匹配即 fail-closed 退出，绝不盲写内存。

---

## 4. 离线回归与实机验收数据

### 4.1 离线单元测试与真实二进制校验
- `python3 tools/test_uma_profiles.py`：17 项仿真与边界测试全部通过（含 `IOService::isInactive()` 停用拦截、共享在途 `storage` `prepareCount != 0` 保护、`0xC79 |= 0x02` Metal `coalesceSegment` 回归、`IOSurface` 可显示位保护及多容量水位线矩阵）。
- `python3 tools/test_uma_profiles.py --drivers 25 <AMDRadeonX5000> <IOAcceleratorFamily2>`：通过本机 macOS 26 真实内核驱动二进制 ABI 解析校验。
- `python3 tools/test_ec_backlight_binary.py build/standalone/NootedRed.kext`：通过。

### 4.2 开机基线三阶段对照（同一硬件、同一双 HiDPI 显示配置）

| 指标 | 修复前（基线） | 第一版（仅孤儿池生效） | 最终版（`D1C17AFD-...`） |
| :--- | :---: | :---: | :---: |
| `orphanedReusableVidMemoryBytes` | `458–881 MiB` | **`0 B`** | **`0 B`** |
| 桌面稳态 `vramFreeBytes` | `12–148 MiB` | `780–1,026 MiB` | **`635–786 MiB`** |
| 开机至桌面 `AMD ERROR! Failed to allocate` | `5,213` 条 | `1,060` 条 | **`0` 条** |
| `vramEvictionWaitTime` / `recoveryCount` | 多次驱逐/围栏超时 | `0` / `0` | **`0` / `0`** |

### 4.3 实机全路径大缓冲压测（`tools/test_uma_live.mm --require-uma`）
在双屏正常点亮（系统已占约 `1.35 GiB` 物理显存）的实时桌面环境下，连续执行 5 条图形路径的 `1 GiB` 及 `2 GiB` 驻留读写校验，累计分配超过 **`8 GiB`**，全程内核 `AMD ERROR! Failed to allocate` 保持 **`0` 条**、`recoveryCount = 0`：

| 路径 | 驻留规模 | 物理空闲显存 (`vramFreeBytes`) | GART 系统内存 (`inUseSysMemoryBytes`) | 释放后回收 | 结果 |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **Metal Private Texture（极限压测）** | `2,048 MiB` | `594 MiB` → 守住 **`456 MiB`** | `61 MiB` → 自动承接 **`1,991 MiB`** | 回落至 `64 MiB`（空闲 VRAM `614 MiB`） | **PASS** |
| **Metal Private Buffer** | `1,024 MiB` | 守住扫描输出预留水位 | 自动分流增长至 **`1,613 MiB`** | 回落至 `125 MiB` | **PASS** |
| **IOSurface（WindowServer 同路径）** | `1,024 MiB` | `706 MiB` → 守住 **`391 MiB`** | `32 MiB` → 自动分流至 **`802 MiB`** | 完全回收 | **PASS** |
| **Metal Shared Buffer** | `1,024 MiB` | 保持 **`588 MiB`** 不挤占 VRAM | `124 MiB` → **`1,148 MiB`** | 回落至 `78 MiB` | **PASS** |
| **OpenGL 2D Texture** | `1,024 MiB` | 守住 **`471 MiB`** | 自动分流，零驱逐等待 | 回落至 **`34 MiB`**（空闲 VRAM `725 MiB`） | **PASS** |
