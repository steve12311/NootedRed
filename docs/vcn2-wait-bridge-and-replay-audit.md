# 2026-12-15 VCN2 意外重启根因排查与跨驱动全面审计报告

本文记录 [PR #25](https://github.com/steve12311/NootedRed/pull/25) 分支的实现和审计。合入版的队列排空和重放保护见 [VCN 说明](vcn.md#诊断与回退)。

> 适用分支：`v1.0.0-pre-release.3-vcn2`（基于上游 `steve12311/NootedRed` `v1.0.0-pre-release.3` / `0194d72`）
>
> 适用环境：Lenovo Yoga 14s ACH 2021 / AMD Ryzen 7 5800H（Cezanne APU，VCN 2.0，PCI `1002:1638`）/ macOS 26.7.3（Build `25G342`）
>
> 证据来源：`/Library/Logs/DiagnosticReports/` 实机崩溃日志 + `/System/Library/KernelCollections/SystemKernelExtensions.kc` 本机内核镜像实时反汇编（`AMDRadeonX5000`、`AMDRadeonX6000`、`AMDRadeonX5000HWLibs`）
>
> 原则：**所有结论均以日志原始字段或实时反汇编指令/偏移为直接依据，不做猜测；尚未闭环的边界问题明确标注。**

---

## 1. 事故现象与实机日志时间线

2026-12-15 `22:53:13` 机器发生一次非预期重启，系统生成：
- 内核 Panic：`Kernel-2026-12-15-225313.panic`（`userspace watchdog timeout: no successful checkins from WindowServer in 120 seconds`）
- `WindowServer` 卡死报告：`WindowServer-2026-12-15-225127.ips`、`WindowServer_2026-12-15-225131_*.userspace_watchdog_timeout.spin`
- 连续 20 份 `.gpuRestart` 报告：`22:47:46` 至 `22:52:41`，约每 14 秒触发一轮通道复位

### 1.1 精确时间线（按 `.gpuRestart` 内部 uptime 还原）

| 时间（本机 / uptime） | 日志来源 | 关键事件与原始字段 |
| :--- | :--- | :--- |
| `22:47:46` / `1:48:32.702505` | `224746.gpuRestart` | `VCN0Dec`（channel 12，`PID 5249 VTDecoderXPCServ`，`VMID=1`）正常完成 `TS 0x4e5f`；此前 30 秒内伴随浏览器/抖音播放，`VTDecoderXPCServ` 发生了 **7 次快速 `FreeAllGpuMappings` + `TaskDestruction`** |
| `1:48:32.706626`（+4.1 ms） | `224746.gpuRestart` | `PID 5249` 执行 `FreeAllGpuMappings` 与 `TaskDestruction`，释放 `VMID=1` 映射 |
| `1:48:32.711331`（+4.7 ms） | `224746.gpuRestart` | `VCN0EncLLQ`（channel 14，`PID 5062 VTEncoderXPCServ`，`VMID=7`，远程桌面）提交 `TS 0x3f0a` 后超时挂起；硬件报告 **`VM Protection Fault (MM): Page GPUAddress = 0x0000000400074000, VMID = 1, R/W = RD, Failing Protection = VALID, READ, Memory Client ID = 29 (VCNU)`** |
| `1:48:38.756` | `224746.gpuRestart` | **Reset #1**：此时 `decUsers == 0`，仅复位 `VCN0Enc`（ch13）与 `VCN0EncLLQ`（ch14），`PSPEvent` 执行完毕。**复位成功：`VCN0EncLLQ` 恢复并连续正常编码 514 帧**（`TS 0x3f0a -> 0x410c`，持续 14.2 秒） |
| `1:48:52.956` | `224807.gpuRestart` | `PID 5249` 新建 `TaskCreation [00001481]`，5 ms 后（`1:48:52.961`）向 `VCN0Dec` 提交 `TS 0x4e60..0x4e64`，**首帧即挂起且无任何 `VM Protection Fault`**；31 ms 后 `VCN0EncLLQ`（`TS 0x410d`）也随之挂起 |
| `1:48:59.767` – `1:53:13.262` | `224807` – `225241.gpuRestart` | 连续 **20 份 `.gpuRestart`、共 24 次复位**，在 `channel 12 VCN0Dec (PID 5249)` 与 `channel 14 VCN0EncLLQ (PID 5062)` 之间交替触发。`225241.gpuRestart`（lines 315–338）证实 **24 次复位全部执行了 `PSPEvent`（即 VCN2 硬件确实完整下电重建）**，但期间两条队列均未能再退休哪怕 1 个真实时间戳 |
| `22:50:47` – `22:53:13` | `WindowServer*.spin` / `225313.panic` | `WindowServer` 主线程阻塞于 `SkyLight -> QuartzCore -> AMDRadeonX5000MTLDriver -> IOAcceleratorFamily2`（`Render::Server callback delayed by 21.29s`，`timed out fence`），120 秒看门狗超时触发整机 Panic 重启 |

### 1.2 与 12-13 / 12-14 历史事故的关键差异

- `12-13` / `12-14` 历史故障表现为“无 `PSPEvent` 的单队列假复位”以及 `MMHUB` 缺少 `REQ` 回读屏障导致的 `VCNU` 首个解码帧页错误，这两项已在前序提交（`66b604d`）中修复（实机 `NRedMMHubReadbackFix=3`、`NRedVCNResetGroupReady=1`）。
- 本次 `12-15` 事故中：
  1. `Reset #1` 触发于 **`VMID=1` 快速 `FreeAllGpuMappings` / `TaskDestruction` 后 4.7 ms**，而不是冷启动后新建 VMID 路径；
  2. 后续 24 次复位期间 **`PSPEvent` 每次都运行了**（多队列联合复位确实把 `active_queue_count` 降到了 0），但 **两个不同 PID（`5249` 和 `5062`）在复位重放阶段互相乒乓拖死**。

---

## 2. 排查与触类旁通审计方法论

为彻底杜绝“头痛医头”与臆测，直接读取本机 `/System/Library/KernelCollections/SystemKernelExtensions.kc` 的 Mach-O `LC_FILESET_ENTRY` 与各 kext 符号表，使用临时 Mach-O object 封装 + `objdump -d` 对以下全部跨驱动桥接面进行系统性反汇编核验：

1. **跨驱动类与虚表全量比对**：扫描 `AMDRadeonX6000` 中所有会被 VCN 桥接实例触达的类（`AMDVCNHWEngine`、`AMDVCN2*`、`AMDHWEngine`、`AMDHWChannel`、`AMDAccelChannel`、`AMDNavi10VideoContext`、`AMDAccelVideoContext`、`AMDAccelVCNContext`），核对它们访问的 `AMDRadeonX5000` `AMDGFX9Hardware`、`AMDGraphicsAccelerator`、`AMDSWScheduler` 的每一个虚表槽位与结构体成员偏移。
2. **任务拆解与队列排空路径**：反汇编 `AMDRadeonX5000_AMDAccelTask::freeAllGPUMappings`、`free`、`releaseVMContext`、`releaseVMID`，核对关闭多路 VideoContext 时 `VCNQueueDrain` 与 VM 释放的时序关系。
3. **TDR 复位与命令重放路径**：反汇编 `AMDRadeonX5000_AMDAccelChannel::resetHardwareAndReplay`、`replayBuffers`、`submitBuffer`，以及 `AMDRadeonX5000HWLibs` 的 `_vcn_stop_queue`、`_queue_decode_2_0_hw_init_ring`、`_queue_decode_2_0_hw_reset_ring`、`_queue_encode_2_0_hw_init_ring`、`_queue_encode_2_0_hw_reset_ring`、`_queue_decode_2_0_wait_for_idle`。

---

## 3. 审计证实的 3 个 GPU/VCN 缺陷与本分支处置方案

### 缺陷 1（P0）：`AMDRadeonX6000_AMDAccelChannel::waitForTimestamp` 跨驱动虚表错位

- **发现路径**：全量扫描 X6000 VCN 类中所有直接调用的 X6000 基类/通道方法时暴露。
- **触发入口**：
  - `AMDRadeonX6000_AMDVCNHWEngine::setSuspendResumeState(bool)`（`0xbe48f98`，系统休眠/息屏路径）内部包含 **7 处**直接调用 `AMDRadeonX6000_AMDAccelChannel::waitForTimestamp(unsigned int)`（`0xbdce4ca`）；
  - `AMDRadeonX6000_AMDAccelVideoContext::submitCPMsg`（`+0x442`）同样直接调用该函数。
- **反汇编实证**：传入的 `this` 实际上是桥接后的 `AMDRadeonX5000_AMDAccelChannel`，其 `this->hardware`（`+0x5c8`）指向 `AMDRadeonX5000_AMDGFX9Hardware`。然而 `AMDRadeonX6000_AMDAccelChannel::waitForTimestamp` 内部存在 **6 处相对 X5000 错位的 `hardware` 虚表调用**（均未被 `VCN::install` 的静态补丁表覆盖）：

| `waitForTimestamp` 内部偏移 | X6000 调用虚表槽 | X6000 期望目标 | X5000 `AMDGFX9Hardware` 同槽位实际目标 | 实际后果 |
| :--- | :--- | :--- | :--- | :--- |
| `+0x087`、`+0x143`、`+0x1bf`、`+0x26e` | `*0x3b0(%rax)` | `getSWScheduler()`（`0xbe3c80c`: `mov 0x20648(%rdi), %rax`） | **`AMDHardware::getASICHangState()`**（返回 32 位整数 `0`；X5000 的 `getSWScheduler()` 在 `+0x3b8`，`0x4383f6a`: `mov 0x20640(%rdi), %rax`） | 返回值 `0` 立即作为 `this` 传入 `AMDSWScheduler::checkTimestamps()` → **瞬时 NULL 解引用内核 Panic** |
| `+0x169` | `*0x2a0(%rax)` | `AMDHardware::isDeviceValid()`（X5000 在 `+0x298`） | **`AMDHardware::invalidateDevice()`** | **直接把正常 GPU 硬件对象标记为失效！** |
| `+0x23a` | `*0x288(%rax)` | `AMDGFX10Hardware::verifyThreadsActive()`（X5000 在 `+0x280`） | 1 字节布尔 getter（`0x4383e4a`: `mov 0x30c(%rdi), %al; and $1, %al`） | 跳过线程活跃性校验并读取无关标志位 |

- **根治方案（`NootedRed/VCN.cpp`）**：
  - 在 `VCN::processKext`（X5000 侧）通过 `RadeonImage::Resolver::method` 解析 `__ZN30AMDRadeonX5000_AMDAccelChannel16waitForTimestampEj`，同时校验映像边界与 `55 48 89 E5` 函数序言；新增 `waitForTimestampBridge` 与 `installWaitForTimestampBridge`，通过 `KernelPatcher::routeMultiple` 拦截 `__ZN30AMDRadeonX6000_AMDAccelChannel16waitForTimestampEj`（前提：`wait5000` 校验通过）。
  - 在桥接函数内检查 `VCN::allocated() && wait5000 && self && safeCastOriginal && pairs[2].oldClass` 并通过 `safeCastOriginal(self, pairs[2].oldClass)` 精确判定 `self` 为 X5000 通道对象后，转发至原生 `AMDRadeonX5000_AMDAccelChannel::waitForTimestamp`；非 X5000 对象（如原生 X6000 独显）或未分配 VCN 时无条件回退原函数。
  - 新增 `ioreg` 状态键：`NRedVCNWaitBridge`（`1`/`0`）、`NRedVCNWaitBridgeCalls`（为避免极端高频调用带来 IORegistry 锁竞争，`setProp32` 写入设置 `<= 64` 次上限）。

---

### 缺陷 2（P1a）：多路 VideoContext 并发拆解时 `VCNQueueDrain` 盲区

- **触发对应**：`224746.gpuRestart` 中 `PID 5249 (VTDecoderXPCServ)` 30 秒内连续 7 次快速拆解 `FreeAllGpuMappings` + `TaskDestruction`，4.7 ms 后触发 `VMID=1` `VCNU` 读页错误（`0x0000000400074000`）。
- **反汇编实证**：
  - `AMDRadeonX5000_AMDAccelTask::freeAllGPUMappings`（`0x4356aaa`）与 `free` → `releaseVMContext` → `releaseVMID`（`0x4376680`）**不会等待 VCN 队列完成，也不会主动刷新 MMHUB TLB**。
  - 既有 `NootedRed/VCN.cpp` 的 `waitForQueue`（原 line 300）限制了 `if (users[first] != 1) return Skipped`，导致只要同一时间存在 **≥2 个并发 VideoContext**（例如浏览器/抖音信息流快速切换视频、旧解码器销毁与新解码器创建重叠），销毁旧上下文时 **`VCNQueueDrain` 会直接跳过排空**；随后旧任务的 `freeAllGPUMappings()` 立即撤销 GPU 页表并释放 `VMID`，若 VCNU 硬件仍在访问该旧任务的在途帧缓冲，即直接触发 `VM Protection Fault (MM, VCNU)`。
  - 此外，既有 `stopQueue` 对 `TimestampChanged` 仅重试 1 次，在持续高帧率并发下容易过早放弃排空。
- **本分支处置策略（对齐上游 `v1.0.0-pre-release.3` pre-release 验证）**：
  - 上游在 `cec1e24` 已整体移除 `VCNQueueDrain` 与 `VCNMinOn`，以恢复完全原生的队列启停路径、消除销毁等待延迟并避免在 pre-release 阶段掩盖真实问题。
  - 本分支严格以上游主线为主，**暂不重新叠加 `VCNQueueDrain`**，以便直接检验上游新版原地重排 `MMHub.hpp` 在高频多路拆解下的真实表现（依靠联合复位与缺陷 3 的伴随重放拦截保活系统并落盘 `.gpuRestart` 证据）；若实机复现 `FreeAllGpuMappings` 后紧跟的 `VCNU` 页错误，可随时参照 `master` 分支（`cdee4b8`）的多用户排空方案（`users >= 1` 快照排空 + 末用户有界 3 次重试）补回。

---

### 缺陷 3（P1b）：`resetHardwareAndReplay` 单 `culpritTask` 机制引发双 PID 伴随队列乒乓复位死循环

- **触发对应**：`224807` – `225241.gpuRestart` 中 `VCN0Dec (PID 5249)` 与 `VCN0EncLLQ (PID 5062)` 连续 24 次完整 `PSPEvent` 复位仍交替卡死、0 帧退休。
- **反汇编实证**：
  - `AMDRadeonX5000_AMDAccelChannel::resetHardwareAndReplay`（`0x4329736`，调用点 `0x43297e5` / `0x43298fd`）在多队列联合复位返回合并后的 `outMask` 后，对掩码中的**所有通道**调用 `replayBuffers(culpritTask)`，但整个函数只传入**唯一一个 `culpritTask`**（本次触发 TDR 的那个进程的 `IOAccelTask`）。
  - 反汇编 `AMDRadeonX5000_AMDAccelChannel::replayBuffers(IOAccelTask*)`（`0x43293be`）证实：
    - `+0x17C`：`ff 90 80 01 00 00`（`callq *0x180(%rax)`）紧接 `+0x182`：`80 8d b8 fe ff ff 20`（`orb $0x20, -0x148(%rbp)`）——对**每一条被重放的命令缓冲**无条件置位 `flags |= 0x20`（`SubmitFlagReplay`）；而正常提交入口 `submitBuffer`（`0x4328e9a`）**从不置位 `0x20`**。
    - `+0x275`：`80 8d b8 fe ff ff 02`（`orb $0x02, -0x148(%rbp)`）——**仅当 `cb->task == culpritTask` 时**才置位 `flags |= 0x02`（`SubmitFlagSkipIB`）。
  - 因此，当 `VCN0Dec`（`PID 5249`）与 `VCN0EncLLQ`（`PID 5062`）同时挂起：
    1. 本轮 `VCN0Dec` 触发联合复位 → `culpritTask = PID 5249` → `VCN0Dec` 的重放帧带 `0x20 | 0x02`（被我们的 Fence-Only 跳过），但 `VCN0EncLLQ` 的重放帧只带 `0x20`（**不含 `0x02`**），原样将已挂起的编码 IB 重放进刚重启的 VCN2 引擎；
    2. 约 7 秒后 `VCN0EncLLQ` 超时触发下一轮联合复位 → `culpritTask = PID 5062` → `VCN0EncLLQ` 被跳过，而 `VCN0Dec` 只带 `0x20` 被原样重放进引擎；
    3. 两条通道由此形成精确的**跨进程乒乓重放死循环**，每次都把刚恢复的 VCN2 再次毒化，直至 120 秒后拖垮 `WindowServer`。
- **根治方案（`NootedRed/VCNRecovery.cpp`，对齐上游 `RadeonImage` 动态校验架构）**：
  - **Fail-Closed 动态指令校验**：在 `VCNRecovery::prepareFaultAccess` 中用 `RadeonImage::match` 动态定位 `__ZN30AMDRadeonX5000_AMDAccelChannel13replayBuffersEP11IOAccelTask` 内的 `orb $0x20`（13 字节：`FF 90 80 01 00 00 80 8D ?? ?? ?? ?? 20`）与 `orb $0x02; movl $0`（17 字节：`80 8D ?? ?? ?? ?? 02 C7 85 ?? ?? ?? ?? 00 00 00 00`），核验两者写入完全相同的负栈偏移 `flags` 字段（`flagsDisp < -4` 防止有符号溢出）且紧随其后清零 `flags + 4`，通过后置位 `replayFlagVerified` 并发布 `NRedVCNReplayFlagVerified = 1`。该匹配不依赖函数内硬编码偏移，已在 Darwin 25（macOS 26.7.3）实机驱动校验通过；Darwin 23/24 尚未经 KDK 实测，若指令调度不同则安全 fail-closed 为 `0`。
  - **联合复位窗口**：当 `VCNRecovery::recover` 成功完成多队列联合复位（`active & (active - 1)`）时，开启 `groupReplayUntilNs = nowNs() + 5s`（单队列复位、复位失败或 `VCNRecovery::unbind` 时立即清零）。
  - **伴随重放安全拦截**：在 `VCNRecovery::commit<Decode>` 中，若 `!skipIB && (flags & 0x20) != 0 && replayFlagVerified && until != 0 && nowNs() <= until`，将伴随通道上带有 `SubmitFlagReplay (0x20)` 的重放帧通过上游动态 IPI `submitFence`（`recordFenceSubmit`）降级为 Fence-Only 退休（正常新提交的帧 `flags & 0x20 == 0`，**绝不受影响**；若伴随路径 IPI 意外失败，安全回退 `original`），一次性清空两条通道上的滞留坏帧、打破乒乓死循环，让用户态 VideoToolbox 收到完成事件后干净重建新帧。
  - **细粒度 `ioreg` 观测**：新增 `NRedVCNReplayFlagVerified`、`NRedVCNFenceReplayDec`、`NRedVCNFenceReplayEnc`、`NRedVCNGroupReplaySkipped`。

---

## 4. 同步审计并确认安全/证伪的项（避免后续误判）

1. **`AMDRadeonX5000HWLibs` 中 `engine + 0x2c` 是 `is_sriov`，而非 DPG 模式**
   - 核验依据：反汇编 `_queue_decode_2_0_wait_for_idle`（`0x460c9e7` vs `0x460ca0c`）证实，`engine + 0x2c` 为 `is_sriov`（裸机 APU 恒为 `0`），而真正的 DPG 模式标志位于 `(*engine_priv) & 0x2`。
   - 结论：裸机上 `_vcn_stop_queue`（`0x460405e`）在 `active_queue_count == 0` 时确实执行 `_engine_uninitialize`，且下一次 `_vcn_start_queue` 调用 `_queue_decode_2_0_hw_init_ring`（`0x460bfa3`）时确实会清零 `0x50(%r14)`。
2. **`_queue_decode_2_0_hw_reset_ring` 未清 `0x50` 评估**
   - 反汇编显示 `_queue_decode_2_0_hw_reset_ring`（`0x460c139`）未像 `_queue_encode_2_0_hw_reset_ring`（`0x460d007`）那样显式清零 `0x50`，`_queue_encode_2_0_hw_init_ring`（`0x460ce69`）仅在 `UVD_RB_SIZE == 0` 时清 `0x50`。但裸机上 `resetEngine` 每次都会把活跃队列全部停至 `0` 并重新执行 `hw_init_ring`，因此无需对 `AMDRadeonX5000HWLibs` 做侵入式二进制补丁。
3. **跨驱动结构体偏移复核（全部 100% 一致）**
   - `AMDGraphicsAccelerator::sendPMCommand`（`0x378` / `0xc78`）
   - `AMDGraphicsAccelerator::countContext`（`0x1f50` / `0x1f60` / `0x1f68` / `0x1f6c`）
   - `AMDSWScheduler`（`0x40` / `0x48` / `0x58`，步长 `0x98`）
4. **备忘观察（当前未修改）**
   - `AMDRadeonX5000_AMDGFX9VMM::programAndInvalidateVM`（`0x438cddf`）仅在 `hubType == 0`（`GFXHUB`）时调用 `disableGfxOff()`（`+0x3e8`），对 `MMHUB` 跳过该调用。当前未发现其直接引发故障的证据，留作后续排查备忘。
5. **开放边界与 2026-12-17 实机硬件闭环**
   - 在 `224807.gpuRestart` 中，`Reset #1`（当时 `decUsers == 0`，只复位了 `Enc`/`EncLLQ`）恢复编码 14.2 秒后，新建的 `VCN0Dec` 首帧 `TS 0x4e60` 在 **没有任何 `VM Protection Fault`** 的情况下即挂起。
   - **2026-12-17 实机压测与四轮硬件实验（见第 6 节）已彻底查清该现象的底层硬件边界**：Cezanne VCN 2.0.2 在发生 `VCNU (0x1D)` MMHUB VM Protection Fault 后，单 IP 级的任何 VCN 复位（含 PGFSM 全 Tile 物理断电至 `0xDEADBEEF` 与 SMU `0x0B/0x0C` 电源循环）均无法恢复 `VCN0Dec` 的取指引擎，必须依赖整卡 `MODE2` ASIC 复位。

---

## 5. 测试、静态分析与构建验收

### 5.1 新增与更新的自动化回归用例
- [test_vcn_recovery.py](../tools/test_vcn_recovery.py) + [vcn-recovery.cpp.in](../tools/fixtures/vcn-recovery.cpp.in)：
  - 针对本机 Darwin 25 真实驱动校验 `replayBuffers` 动态特征匹配与篡改后 fail-closed 行为，并校验 X5000/X6000 `waitForTimestamp` 符号存在性；
  - 单元测试覆盖多队列联合复位开启 5s 窗口、单队列/失败复位及 `unbind` 清零窗口、窗口内 `SubmitFlagReplay (0x20)` 伴随帧拦截与 `recordFenceSubmit` 分通道计数（`Dec`/`Enc`/`GroupReplaySkipped`）、正常新帧（`flags = 0`）绝不误拦、超时失效及未校验 fail-closed。
- [test_vcn_engine_bridge.py](../tools/test_vcn_engine_bridge.py)：覆盖 `waitForTimestampBridge` 对桥接 X5000 通道转发 `wait5000` 并计数（含 `<= 64` 写入上限断言），对原生 X6000 通道、`nullptr` 及未分配状态回退 `wait6000Original`。

### 5.2 实机执行结果（全部通过）
- `clang++ --analyze`（完整 `-mkernel -fapple-kext` 参数）：`NootedRed/VCN.cpp` 与 `NootedRed/VCNRecovery.cpp` 均 **CLEAN（0 告警）**
- `python3 tools/test_vcn_recovery.py --native 25 /` — **PASS**（含本机 Darwin 25 驱动实机校验）
- `python3 tools/test_vcn_engine_bridge.py` — **PASS**
- `python3 tools/test_vcn_engine_lifetime.py` — **PASS**
- `python3 tools/test_vcn_kernel_install.py` — **PASS**
- `python3 tools/test_vcn_kernel_abi.py --sanitize` — **PASS**
- `python3 tools/test_vcn_native_load.py` — **PASS**
- `python3 tools/test_vcn_task_gate.py` — **PASS**
- `python3 tools/test_audio_fix.py --native /` — **PASS**（含本机 `AMDRadeonX6000Framebuffer` 与 `AppleGFXHDA`）
- `python3 tools/test_vp9_parser.py`、`test_vp9_dynamic.py`、`test_vt_decoder_admission.py`、`test_ec_backlight_service.py`、`test_vpf_baseline.py`、`test_display_baseline.py` — **PASS**
- `python3 tools/build_standalone_kext.py` — **PASS**（38 个源文件，VCN 模块零告警；产物 `build/standalone/NootedRed.kext`）
- `python3 tools/test_vcn_package_dependencies.py`、`tools/test_ec_backlight_binary.py`、`plutil -lint`、`codesign --verify` 及本机 `BootKernelExtensions.kc` 新增导入符号核验（6/6 全部存在）— **PASS**

### 5.3 上机部署后的 `ioreg` 核验清单

替换 EFI 中的 `NootedRed.kext` 并重启后，执行：

```sh
ioreg -l | grep -E "NRedMMHub|NRedVCN|NRedAudio"
```

预期核心状态键：
- `NRedMMHubReadbackFix = 3`
- `NRedVCNResetFix = 1`、`NRedVCNResetGroupReady = 1`
- `NRedVCNFenceReplayFix = 1`、`NRedVCNFenceReplayReady = 1`
- `NRedVCNWaitBridge = 1`（新增：X6000→X5000 `waitForTimestamp` 跨驱动桥接生效）
- `NRedVCNWaitBridgeCalls`（新增：休眠/息屏或 `submitCPMsg` 触发次数，上限 64）
- `NRedVCNReplayFlagVerified = 1`（新增：`replayBuffers` 的 `0x20`/`0x02` 标志位动态校验通过）
- `NRedAudioFix = 2`、`NRedAudioNativeProfiles = 1`
- 运行时诊断计数：`NRedVCNResets`、`NRedVCNResetGroupCount`、`NRedVCNFaultCount`、`NRedVCNFenceReplayDec`、`NRedVCNFenceReplayEnc`、`NRedVCNGroupReplaySkipped`
