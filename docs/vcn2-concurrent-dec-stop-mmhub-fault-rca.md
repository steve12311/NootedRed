# VCN 2.0.2 并发编码期间停止解码队列触发 MMHUB 页错误（0x1C / 0x1D）根因分析与修复报告

本文记录 [PR #25](https://github.com/steve12311/NootedRed/pull/25) 的原始实验和设计。合入版的复位顺序及验收状态见 [VCN 说明](vcn.md#并发编解码时的解码环)。

- **日期**：2026-12-17
- **硬件平台**：Lenovo Yoga 14s ACH 2021（AMD Ryzen 7 5800H / Cezanne，PCI ID `1002:1638`，RID `0xC5`，VCN 2.0.2 `0x20002`）
- **系统环境**：macOS 26.7.3（Build `25G342`，Darwin 25.6.0）
- **驱动分支与验证构建**：`NootedRed` 分支 `v1.0.0-pre-release.3-vcn2`，验证通过产物 `SHA-256: 823050bfb50b09259201e410c9f1a6b4148fe397440d21695bcd55f17ba2a1ed`
- **关联文档**：前序跨驱动审计（`waitForTimestamp` 桥接、双 PID 乒乓复位与 `SubmitFlagReplay` Fence-Only 重放、上游 `VCNQueueDrain` 合并审计）见 [`vcn2-wait-bridge-and-replay-audit.md`](vcn2-wait-bridge-and-replay-audit.md)

---

## 1. 故障现象与核心结论

### 1.1 现象摘要
当系统同时存在 **持续硬件编码（`VCN0EncLLQ`，典型日常场景为 UU 远程推流）** 与 **硬件解码会话启停（`VCN0Dec`，如浏览器播放/关闭视频、解码进程切换或异常退出）** 时，会偶发（在压测下 20–40 秒稳定必现）触发一次 **MMHUB VM Protection Fault**，故障客户端为 `Memory Client ID = 28 (0x1C, VCN)` 或 `29 (0x1D, VCNU)`，保护位为 `VALID, READ` / `VALID, READ, NACK`，故障页位于用户进程 4 GB 虚拟地址空间（`0x00000004_00xxxxxx`）。

一旦该 MMHUB 页错误在 Cezanne VCN 2.0.2 上发生，VCN 硬件即进入不可通过单 IP 复位恢复的死锁态（实测即便将 10 个 VCN Tile 物理断电至 `0xDEADBEEF` 再经 SMU `PowerDownVcn(0)`/`PowerUpVcn(0)` 与 PSP DPG SRAM 重载，下一笔提交仍立即锁死在 `DecRptr = 0`），最终引发连续 GPU Reset 乃至 `WindowServer` 120 秒看门狗重启。

### 1.2 一句话根因结论
**在 `VCN0EncLLQ` 活跃保持 VCN 核心持续上电期间，Apple 原生 `AMDVCNHWEngine::stopQueue(VCN0Dec)` 在解码用户计数归零后会立即执行 `_queue_decode_2_0_hw_reset_ring`（`0x0460c139`）；该函数将 `fw_shared[0x34]`（DPG `rb_wptr`）和 MMIO `RPTR/WPTR` 清零，但从未清零 `fw_shared[0x30]`（DPG `rb_rptr`），也未等待在线 VCN 固件完成 `fw_shared[0x39]`（`FW_QUEUE_RING_RESET`）握手且未清空环内旧 IB 条目，导致持续在线的 VCN 固件看到 `fw_shared[0x30] != fw_shared[0x34]` 后发生环回绕，重放环中残留的已退出进程旧 `VMID` IB，访问已被 `SDMA0 VMPT` 解映射（`VALID = 0`）的页表并触发 `0x1C/0x1D` MMHUB 页错误。**

### 1.3 修复结果
通过在 `AMDRadeonX6000_AMDVCN2HWEngine` 虚表层实现跨版本 ABI 校验的 **`VCNDecKeepAlive`** 生命周期防护（编码活跃时推迟解码环复位、再次解码时复用活环、待编码全部停止或系统休眠时一并刷出整核下电，零新增 `boot-args`），将此前 **12–36 轮（20–40 秒）必现** 的压测降至 **连续 135 轮（152.5 秒、810 次强杀解码 + 19 轮编码启停 + 真实 UU 远程并发）0 页错误、0 复位**。

---

## 2. 原始现场证据对照（4 份 `.gpuRestart` 报告）

本机共采集并归档了 4 份独立的 VCN MMHUB VM Protection Fault 报告（2 份日常真实使用，2 份压测复现）：

| 报告文件 | 场景 | 故障页 GPU VA | 故障 VMID / Client / 保护位 | 关键时间线证据 |
| :--- | :--- | :--- | :--- | :--- |
| `Kernel_2026-12-13-222527.gpuRestart` | 日常（UU 远程 + 播放） | `0x0000000400030000` | `VMID=4` / `29 (0x1D VCNU)` / `VALID, READ` | `VCN0Dec` 与 `VCN0EncLLQ` 均开启；故障 `VMID=4` 与挂起通道 `FirstPendingCB`（`VMID=6/11`）**不同** |
| `Kernel_2026-12-15-224746.gpuRestart` | 日常（UU 远程 + 播放） | `0x0000000400074000` | `VMID=1` / `29 (0x1D VCNU)` / `VALID, READ` | `VCN0Dec` 在 `1:48:32.702505` 完成最后一帧（`CompletedTS == SubmittedTS == 0x4e5f`）且**再无任何新解码提交**；仅 **8.8 ms 后**（`1:48:32.711331`）`VCN0EncLLQ`（`VMID=7`）新提交即挂起，故障落在已退出解码会话的 `VMID=1` |
| `Kernel_2026-12-17-174506.gpuRestart` | 压测（`EncLLQ` + `--race-kill`） | `0x0000000400900000` | `VMID=3` / `29 (0x1D VCNU)` / `VALID, READ, NACK` | `VCN0Dec` 完成 `0x5eb`（`.220698`），10 ms 后 `VCN0EncLLQ` 完成 `0x702`（`.230528`），4.7 ms 后（`.235272`）`EncLLQ` 挂起，故障发生在 `VMID=3` |
| `Kernel_2026-12-17-185349.gpuRestart` | 压测（`EncLLQ` + `--race-kill`） | `0x000000040014c000` | `VMID=8` / `28 (0x1C VCN)` / `VALID, READ, NACK` | `VCN0Dec` 完成 `0x580`（`0:03:02.809460`），312 ms 后新解码进程（`PID 1685`，`VMID=5`）提交 `0x581` 直接挂起，而故障落在先前的 `VMID=8`、`Client=0x1C (VCN)` |

### 关键规律提取
1. **故障必在 `CompletedTS == SubmittedTS` 之后发生**：`12-15` 真实崩溃直接证明，即便 `VCN0Dec` 在完成最后一帧后**从未提交新帧**，也能在 8.8 ms 内触发旧 `VMID` 读缺页并锁死整个 VCN。
2. **故障客户端覆盖 `0x1C (VCN)` 与 `0x1D (VCNU)`**：均为 VCN 硬件 DMA 引擎对 `VALID = 0` 页表项发起的**读操作**（`R/W = RD`，`Failing Protection = VALID, READ, NACK`），说明 `SDMA0 VMPT` 已经完成了 PTE 清除与 MMHUB TLB 失效，随后 VCN 硬件仍去读取该已解映射的虚拟地址。
3. **强依赖 `VCN0EncLLQ` 并发**：
   - 纯 4 路解码 `--race-kill`（**不运行 `EncLLQ`**）：连续跑 **55 轮（330 次强杀解码进程）**，**0 故障**；
   - 同等解码负载叠加 `2560x1600 EncLLQ`：**12 / 13 / 36 轮（20–40 秒）100% 稳定复现**。

---

## 3. 排查与证伪过程（排除所有伪根因）

在锁定最终根因之前，我们对每一条可能产生 `VALID, READ, NACK` 的路径逐一进行了 macOS 26 `SystemKernelExtensions.kc` 二进制反汇编与真机实测验证，明确排除了以下候选假设：

| 阶段 | 候选假设 | 二进制与真机实测证据 | 判定 |
| :--- | :--- | :--- | :--- |
| **事后恢复（方案 A）** | TDR 时补发完整静态下电（UMC/VCPU 停摆 + 时钟门控 + PGFSM 全 Tile 断电至 `0xDEADBEEF`）+ SMU `PowerDownVcn(0)`/`PowerUpVcn(0)` + PSP DPG SRAM 重载 | 10/10 次实测 `PreSmuPgfsm = 0xAAAAAA`、`PreSmuLmi2 = 0xDEADBEEF`、SMU 返回 `OK (1)`、重载后 `PostUvdStatus = 2`；但下一笔正常解码提交仍立即锁死在 `DecRptr = 0`、`UvdStatus = 0x26` | **证伪**：硬件边界决定事后单 IP 复位不可恢复，必须事前防触发 |
| **软件排空假设** | 进程销毁时 `freeAllGPUMappings` 未等 VCN 帧完成即解映射 | 反汇编证实 `AMDNavi10VideoContext::contextStop` 已调 `eventMachine->finishAllStamps()`，`AMDAccelMemoryMap::releaseFromGPUPageTable` 已将 `&map->event` 加入 `SDMA0 VMPT` 屏障，且真实崩溃均发生在 `CompletedTS == SubmittedTS` 后 4–15 ms | **证伪**：原生软件时间戳屏障已生效 |
| **Gap 1（`VCNDecodeIdle`）** | `_queue_decode_2_0_wait_for_idle` 在 `EncLLQ` 并发下未等硬件引擎排空（`UVD_STATUS[0]` / `CONTEXT_BUSY[15:13]` / `RegDecRptr`） | 实机挂钩测得 17/17 次并发停队列 `dpgPause = 0xC`（原生代码已走 `UVD_STATUS & 1 == 0` 等待分支）、`BusyUvd = 0/17`、`BusyCtx = 0/17`；同时证实 DPG 模式下轮询 MMIO `0x264` 会 17/17 次触发 5 秒超时（硬件读指针在 `fw_shared[0x30]`） | **证伪并彻底回退**：`stopQueue` 时解码引擎硬件已经空闲 |
| **Gap 2（`VCNVmidGuard`）** | `AMDRadeonX5000_AMDHWVMM::waitForVMID` 在 `slot.owner == nullptr` 时跳过 `slot.event` 同步，或 `releaseVMContext` 提前释放页目录 | 实机 `NRedVCNVmidGuard = 1` 全速压测 20.4 秒，捕获 `NRedVCNVmidReuseNull = 162`，但 **`NRedVCNVmidReusePending = 0`（0/162）**；`NRedVCNVmidReleaseMm = 0`（反汇编确认 `AMDHWVMContext::unmapVA @ 0x04374e42` 在最后映射清除时即直接调用 `releaseVMID`）；第 12 轮依然准时触发 `VMID=8, Client=0x1C, 0x40014c000` 故障 | **证伪并彻底回退**：不是 MMHUB VMID 槽位事件竞态 |

### 3.1 事后单 IP 复位硬件边界实证细节（四轮递进硬件实验）

在转向“事前防触发”之前，我们先在同台 Cezanne 实机完成了四轮递进式硬件实验，彻底核实了 macOS `AMDRadeonX5000HWLibs`（映像基址 `0x4582000`）下 VCN 2.0.2 在发生 MMHUB 页错误后的硬件复位边界：

- **关键实机反汇编偏移与寄存器布局**：
  - VCN 引擎上下文：`engine + 0x10 = ctx`；`ctx + 0x00 = flags`（`0x08 = PG_EN`，`0x10 = IN_RESET`）；`ctx + 0x268 = ipVersion (0x20002)`；`ctx + 0x35C = dpgPaused`；`ctx + 0x388 = fw_shared`（`+0x04 pagefault_status`、`+0x30 rptr`、`+0x34 wptr`、`+0x38 reset_flags`、`+0x39 decode_queue_mode`）。
  - VCN 2.0 寄存器（`block = 1`）：`0x00 UVD_PGFSM_CONFIG`、`0x01 UVD_PGFSM_READ_STATUS`、`0x04 UVD_POWER_STATUS`、`0x14 DPG_PAUSE`、`0x16 SCRATCH9`、`0x3B CONTEXT_BUSY`、`0x1FD UVD_LMI_CTRL2`、`0x258 UVD_VCPU_CNTL`、`0x260 UVD_SOFT_RESET`、`0x264/0x265 DecRptr/DecWptr`、`0x269 DecCntl`、`0x26F UVD_STATUS`、`0x5E4/0x5E5 EncLlqRptr/Wptr`、`0x628/0x629 DecBarHi/Lo`。
  - PowerPlay / SMU 接口：`_PECI_LockPowerPlayOnly`（`0x4652135`）、`_PHM_PowerGateVCN`（`0x46431d6`）、`_PhwRenoir_PowerGateVCN`（`0x478425b`）、`_engine_2_0_static_uninitialize`（`0x460a22e`）、`_engine_2_0_dpg_uninitialize`（`0x460b4a5`）。
- **四轮事后复位实验实测摘要**：
  1. **只读基线**：证实 `UVD_SOFT_RESET (0x260)` 被 PSP 锁定恒读 `0xFFFFFFFF`，Apple `cgs->pmRequestPower` 为空桩；
  2. **SMU `PowerDownVcn/PowerUpVcn(param=1)` + 重置前环指针抓拍**：17/17 返回 `OK (1)`，复位前 `DecBar == RingAddr`、`DecWptr = 0x500`、`FwWptr = Scratch9 = 0x80000500`，但 `DecRptr = 0`、`FwRptr = 0`（解码引擎未取指 1 个 dword）；
  3. **SMU `param=0`（对齐 Linux `renoir_ppt.c`）**：`fw_shared[0x04/0x08/0x38]` 恒为 `0`，SMU 返回 `OK (1)`，`PostUvdStatus = 2 (IDLE)`，但下笔提交仍锁死在 `DecRptr = 0`、`UvdStatus = 0x26`；
  4. **完整静态下电 + PGFSM 全 Tile 物理断电 + SMU `0x0B(0)/0x0C(0)` + PSP DPG SRAM 重载**：10/10 次实测 `PreSmuPgfsm = 0xAAAAAA`、`PreSmuPwr = 0x901`、`PreSmuLmi2 = 0xDEADBEEF`（证实 10 个 VCN Tile 全部物理断电），重载后 `PostUvdStatus = 2`，然而下笔提交（`DecWptr = 0x3C0`）依旧锁死在 `DecRptr = 0`、`UvdStatus = 0x26`。
- **工程定论**：与 Linux 主线 `amdgpu` 一致（Linux 对 VCN 2.0 挂起直接升级整卡 `MODE2` ASIC Reset），Cezanne VCN 2.0.2 在 MMHUB 页错误后无法通过单 IP 复位恢复；所有实验性 SMU/StaticPG 补丁均已彻底撤回，唯一正道是事前阻止页错误发生。
- **高频采坑规范沉淀**：
  - 高频遥测采集务必使用 `ioreg -r -d 1 -w0 -n IGPU`（避免 `ioreg -l` 在 TDR 时争抢 IORegistry 全局锁）；
  - `PGFSM = 0xAAAAAF / 0xAAAAAA` 时 VCN Tile 寄存器读出为 `0xDEADBEEF`，访问前需先判活。

---

## 4. 真根因剖析（内核反汇编 + 免重启对照实验）

### 4.1 为什么“纯解码 55 轮 0 故障”而“并发 `EncLLQ` 12–36 轮必死”？

反汇编 macOS 26 的 `AMDRadeonX6000` 与 `AMDRadeonX5000HWLibs` 完整调用链，两个场景的分叉点精确落在 **`_vcn_stop_queue`**（`0x04603fce`）：

```text
AMDRadeonX6000_AMDVCNHWEngine::stopQueue(channel = 8 /* VCN0Dec */)  @ 0x0be48e0e
  ├─ decl [engine + 0x2B8]          // decUsers: 1 -> 0
  ├─ if (decUsers == 0 && enabled):
  │    └─ AMDVCN2HWEngine::releaseHardware(8)                        @ 0x0be4a24a
  │         └─ AmdTtlServices -> _vcn_stop_queue(vcn, decQueue)      @ 0x04603fce
  │              ├─ queue->0xe8()   // _queue_decode_2_0_wait_for_idle (UVD_STATUS[0] == 0)
  │              ├─ queue->0xd8()   // 队列状态确认
  │              ├─ if (vcn->flags & 0x12):  // 0x02 = DPG 模式（VCN2 恒成立）
  │              │    └─ queue->0x80() -> _queue_decode_2_0_hw_reset_ring @ 0x0460c139  <-- 缺陷点！
  │              ├─ decQueue->active &= ~1; activeQueueCount--
  │              ├─ if (vcn->flags & 0x02): _engine_2_0_pause_dpg    @ 0x0460bce2
  │              └─ if (activeQueueCount == 0):
  │                   └─ _vcn_stop_core()   // 仅在 encUsers == 0 时执行，整核断电清空固件与 SRAM！
  └─ if ((decUsers | encUsers | ...) == 0):
       └─ 禁用全部 Ring、禁用中断、enabled = 0
```

### 4.2 缺陷函数逐指令拆解：`_queue_decode_2_0_hw_reset_ring`（`0x0460c139`）

在 `VCN0EncLLQ` 活跃时，`activeQueueCount` 由 2 降至 1（不为 0），**`_vcn_stop_core` 不会被调用，VCN 2.0.2 VCPU 固件持续在线处理编码任务**。此时 `_queue_decode_2_0_hw_reset_ring` 对正在运行的 VCN 硬件执行了以下操作：

```asm
; _queue_decode_2_0_hw_reset_ring @ 0x0460c139 (AMDRadeonX5000HWLibs)
0x01e..0x03d: UVD_RBC_RB_CNTL (0x269)      |= 0x10000          ; 置 RB_NO_FETCH
0x042:        fw_shared[0x39]              |= 0x01             ; multi_queue.decode_queue_mode |= FW_QUEUE_RING_RESET
0x050..0x06f: UVD_POWER_STATUS (0x04)      |= 0x80000000       ; STALL_DPG_POWER_UP
0x07d..0x084: UVD_RBC_RB_RPTR (0x264)       = 0x00000000       ; 清 MMIO RPTR
0x089:        fw_shared[0x34]               = 0x00000000       ; 清 DPG WPTR  <-- !!!
;             [缺失 1] 从未清零 fw_shared[0x30] (DPG RPTR 仍停留在旧值，如 0x240)！
;             [缺失 2] 从未等待 VCN 固件确认 fw_shared[0x39] 的 RING_RESET 握手！
;             [缺失 3] 从未将解码 Ring Buffer 中已提交的旧 IB 槽位清零或填充 NOP！
0x09a..0x0a1: UVD_SCRATCH9 (0x16)           = 0x00000000
0x0af..0x0b6: UVD_RBC_RB_WPTR (0x265)       = 0x00000000       ; 清 MMIO WPTR
0x0c4..0x0e3: UVD_POWER_STATUS (0x04)      &= 0x7FFFFFFF
0x0e8:        fw_shared[0x39]              &= ~0x01            ; 立刻解除 FW_QUEUE_RING_RESET
```

同时，紧随下一次解码会话启动时执行的 **`_queue_decode_2_0_hw_init_ring`（`0x0460bfa3`）** 在 `0x10d..0x17e` 存在完全相同的遗漏：它重新清零 `0x264`、`fw_shared[0x34]`、`0x16`、`0x265`，**同样从未清零 `fw_shared[0x30]`**。

### 4.3 完整致死时序链

1. 解码进程 A（分配 `VMID = 8`，映射视频缓冲 `0x40014c000`）向 `VCN0Dec` 提交若干帧后，Ring 槽位写入了指向 `VMID = 8` / `0x40014c000` 的 IB，`fw_shared[0x30]`（`rb_rptr`）与 `fw_shared[0x34]`（`rb_wptr`）同步推进至非零位置（例如 `0x240`）。
2. 解码帧完成（`CompletedTS == SubmittedTS`），进程 A 关闭或被强杀：
   - `AMDAccelMemoryMap::releaseFromGPUPageTable` 通过 `SDMA0 VMPT` 将 `VMID = 8` 下的 `0x40014c000` PTE 置为无效（`VALID = 0`）并刷新 MMHUB TLB；
   - `AMDAccelVCNContext::stop` 调用 `AMDVCNHWEngine::stopQueue(8)`，`decUsers` 由 `1 → 0`。
3. 由于 `VCN0EncLLQ` 仍在运行（`encUsers > 0`），VCN 核心不下电；`_queue_decode_2_0_hw_reset_ring` 在固件在线状态下将 `fw_shared[0x34]` 强行改写为 `0` 并立即释放 `fw_shared[0x39]`，而 **`fw_shared[0x30]` 仍为 `0x240`**。
4. 正在运行编码任务的 VCN 固件轮询解码队列共享区时，观测到 `rptr (0x240) != wptr (0x000)`，判定环形缓冲区回绕，从 `0x240` 一路取指回绕至 `0x000`，**重新执行 Ring 中残留的进程 A 旧解码 IB**。
5. VCN DMA 引擎（`Client 0x1C VCN` 或 `0x1D VCNU`）按旧 IB 中的 `VMID = 8` 读取已被清除 PTE 的 `0x40014c000` → 触发 **`VM Protection Fault (MM): VALID, READ, NACK`** → VCN 2.0.2 总线/引擎永久锁死。

> **为什么 Linux 主线 `amdgpu` 不会触发此问题？**
> 在 Linux `drivers/gpu/drm/amd/amdgpu/vcn_v2_0.c` 中，VCN 2.0 在 `vcn_v2_0_start` 时一次性初始化解码与编码环，在所有引擎全部空闲并执行 `vcn_v2_0_stop`（整核断电）前，**从不在编码活跃期间单独停止、复位或重建解码环**。这是 Apple `AMDRadeonX6000` 按单队列引用计数动态启停 `VCN0Dec` 所特有的路径缺陷。

### 4.4 免重启对照实验（Test C）一锤定音

在未改动任何内核代码、未重启系统的条件下，对原版 20–40 秒必死的压测（`2560x1600 EncLLQ` + 6 路 `--race-kill/--mid-kill`）仅增加一个**唯一变量**：后台常驻 1 个低速解码锚点进程（每 200 ms 解 1 帧，保持 `decUsers >= 1`，阻止 `stopQueue(8)` 进入 `releaseHardware(8)` / `_queue_decode_2_0_hw_reset_ring`）：

| 测试组 | 条件差异 | 结果 | 故障 / 复位数 |
| :--- | :--- | :--- | :--- |
| 基线（无锚点，3 次重复） | 允许 `stopQueue(8)` 在 `EncLLQ` 活跃时反复执行 | 第 **12 / 13 / 36 轮（20–40 秒）** 全部崩溃 | 100% 触发 MMHUB 页错误 |
| **Test C（常驻锚点）** | 仅阻止 `stopQueue(8)` 归零，其余强杀风暴与编码负载完全一致 | 满载通过 **79 轮 / 90.6 秒（474 次强杀 + 854 次 MMHUB VMID 复用）** | **0 页错误、0 复位**，压测后 4K 解码与 1080p 编码均正常 |

对照实验以 100% 确定性证明：**真根因严格且唯一地位于 `EncLLQ` 活跃期间的 `VCN0Dec` 单独 `stopQueue` / `hw_reset_ring` 路径**。

---

## 5. 修复方案设计：`VCNDecKeepAlive`

### 5.1 为什么选择“并发期间推迟解码环复位”，而非硬修 `hw_reset_ring` 寄存器写序？
1. 即使在 `_queue_decode_2_0_hw_reset_ring` 中补写 `fw_shared[0x30] = 0` 与清空环内存，CPU 侧对多处 MMIO/SRAM 的非原子复位与正在执行 `EncLLQ` 的 VCN VCPU 固件之间依然存在微秒级异步竞态；
2. 只要 `EncLLQ` 仍在运行，VCN 硬件核心本身就已经处于上电态，**保留解码环处于干净的 `rptr == wptr` 状态不产生任何额外功耗，还省去了每次切换视频时重复 `hw_reset_ring` + `hw_init_ring` 的开销**；
3. 当最后一个编码会话退出（`encUsers: 1 → 0`）或系统休眠时，立刻补发被推迟的原生 `releaseHardware(8)`，与 Linux `amdgpu` 语义完全对齐：整核下电时一并干净释放，纯解码场景下零干预、零空闲功耗回归。

### 5.2 状态机与全边界安全设计

实现位于 [`NootedRed/VCNRecovery.cpp`](../NootedRed/VCNRecovery.cpp)（随 `VCNRecovery::installReset` 一起启用，零新增 `boot-args`，发布状态键 `NRedVCNDecKeepAlive = 1`）。在 `AMDRadeonX6000_AMDVCN2HWEngine` 虚表上通过既有 `VCNQueueLayout::readStop` 跨版本 ABI 验证后，原子挂钩 3 个虚表槽位：
- `+0x2D0`：`AMDRadeonX6000_AMDVCN2HWEngine::initHardware(eAMDAccelVideoChannel)` → `initHardwareHook`
- `+0x2D8`：`AMDRadeonX6000_AMDVCN2HWEngine::releaseHardware(eAMDAccelVideoChannel)` → `releaseHardwareHook`
- `+0x280`：`AMDRadeonX6000_AMDVCNHWEngine::setSuspendResumeState(bool)` → `suspendResumeHook`

各场景行为如下：

| 场景 | 触发条件 | 动作与不变量保证 | 遥测键 |
| :--- | :--- | :--- | :--- |
| **1. 纯解码启停** | `encUsers == 0` | 直通原生 `initHardware(8)` / `releaseHardware(8)`，立即执行 `_vcn_stop_core` 整核下电 | 无拦截 |
| **2. 并发关闭解码** | `channel == 8`、`!suspending`、`enabled == 1`、`decUsers == 0`、`encUsers > 0` | 置 `decDeferred = true`，直接返回 `true`（**跳过 `_queue_decode_2_0_hw_reset_ring`**） | `NRedVCNDecStopDeferred++` |
| **3. 并发再次解码** | `channel == 8`、`!suspending`、`enabled == 1`、`decDeferred == true` | 原子清 `decDeferred = false`，直接返回 `true`（**复用活环，跳过 `_queue_decode_2_0_hw_init_ring`**） | `NRedVCNDecStartReused++` |
| **4. 编码全部退出** | `channel == 10 (EncLLQ)` 原生释放完成后，若 `decDeferred == true` 且 `decUsers == 0 && encUsers == 0` | 原子清 `decDeferred = false`，紧随 `EncLLQ` 之后调用原生 `releaseHardware(8)`；此时 `Enc/EncLLQ` 已停且 DPG 已解除暂停，`_vcn_stop_queue(dec)` 立即触发 `_vcn_stop_core` 完整断电 | `NRedVCNDecStopFlushed++` |
| **5. 系统休眠 / 唤醒** | `setSuspendResumeState(false)` | 置 `suspending = true`（确保休眠流程中 `releaseHardware(8)` 永不被推迟），在 `releaseHardware(10)` 后或休眠前后确保将任何残留 `decDeferred` 彻底刷出；唤醒时清零 `decDeferred` | `NRedVCNDecStopFlushed++` |
| **6. TDR 联合复位 / 解绑** | `VCNRecovery::recover` / `VCNRecovery::unbind` | `recover` 将 `decDeferred` 纳入 `stopMask` 一并停止并清标志，但仅重启 `active`（仍有活跃用户的队列）；`unbind` 重置 `decDeferred` 与 `suspending` | 保持 HWLibs `activeQueueCount` 严格一致 |

---

## 6. 验证与回归测试记录

### 6.1 单元测试与 ABI 校验
- 新增/扩展测试：[`tools/test_vcn_recovery.py`](../tools/test_vcn_recovery.py)、[`tools/fixtures/vcn-recovery.cpp.in`](../tools/fixtures/vcn-recovery.cpp.in)
- 全部通过（含 `-Wall -Wextra -Werror -fsanitize=address,undefined`）：
  - `python3 tools/test_vcn_power_trace.py` → `PASS`
  - `python3 tools/test_vcn_recovery.py --native 25 /` → `PASS Darwin 25 MMIO/SDMA, fault ABI, reset, three replay slots and HWLibs` + `PASS VCN concurrent Dec keep-alive defer, reuse, flush, suspend/resume and TDR reset`（覆盖纯解码直通、并发延迟/复用/刷出顺序、休眠刷出、双活跃休眠、TDR 联合复位与 `unbind`）
  - `python3 tools/test_vcn_engine_bridge.py` → `PASS`
  - `python3 tools/test_vcn_package_dependencies.py build/standalone/NootedRed.kext/Contents/Info.plist` → `候选依赖与渲染基线一致`
  - `plutil -lint`、`codesign --verify --deep --strict` → 全部 `OK`

### 6.2 真机 EFI 实测验收（开启真实 UU 远程推流，无任何用户态锚点）
- **部署产物**：`SHA-256: 823050bfb50b09259201e410c9f1a6b4148fe397440d21695bcd55f17ba2a1ed`，开机确认 `NRedVCNDecKeepAlive = 1`、`NRedVCNResetFix = 1`、`NRedVCNResetGroupReady = 1`、`NRedMMHubReadbackFix = 3`。

| 实测轮次 | 压测负载 | 持续时间 / 轮数 / 强杀数 | `NRedVCNDecStopDeferred` / `StartReused` | `FaultCount` / `Resets` | 压测后功能回归 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **修复前基线** | `2560x1600 EncLLQ` + 6 路 `--race-kill/--mid-kill` | **20–40 秒 / 12–36 轮**即死 | — | **每次必现 1 次页错误并锁死** | VCN 永久挂起 |
| **修复后第 1 轮** | 同上（原版无锚点 90 秒全速压测） | **91.3 秒 / 80 轮 / 480 次强杀** | `82` / `81` | **`0` / `0`** | `CLEAN_DEC_1` 8/8、`CLEAN_ENC_1` 350/350、`CLEAN_DEC_2` 8/8 |
| **修复后第 2 轮** | 60 秒混合风暴（19 次 `2560x1600 EncLLQ` 启停循环 + 6 路 `--race-kill/--mid-kill` + 真实 UU 远程推流） | **61.2 秒 / 55 轮 / 330 次强杀 + 19 轮编码启停** | 累计 `137` / `136` | **`0` / `0`** | `POST_DEC` 8/8、`POST_ENC` 336/336 |
| **累计总计** | 连续双轮极限混合压测 | **152.5 秒 / 135 轮 / 810 次强杀 + 19 轮编码启停** | **`137` 次拦截 / `136` 次复用** | **`0` / `0`** | 全部通过，系统零卡顿 |
