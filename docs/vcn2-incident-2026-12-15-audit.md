# 2026-12-15 VCN2 意外重启根因排查与跨驱动全面审计报告

> 适用分支：`v1.0.0-pre-release.3-vcn2`（基于上游 `steve12311/NootedRed` `v1.0.0-pre-release.3` / `0194d72`）  
> 适用环境：Lenovo Yoga 14s ACH 2021 / AMD Ryzen 7 5800H（Cezanne APU，VCN 2.0，PCI `1002:1638`）/ macOS 26.7.3（Build `25G342`）  
> 证据来源：`/Library/Logs/DiagnosticReports/` 实机崩溃日志 + `/System/Library/KernelCollections/SystemKernelExtensions.kc` 本机内核镜像实时反汇编（`AMDRadeonX5000`、`AMDRadeonX6000`、`AMDRadeonX5000HWLibs`）  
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

---

## 6. 2026-12-17 实机压测复现与 Cezanne VCN 2.0.2 单引擎复位硬件边界实证

在部署 `cd1214c` 后，为彻底查清“`VCNU (0x1D)` 触发 MMHUB VM Protection Fault 后，为何即使执行了完整 `PSPEvent` 复位，后续 `VCN0Dec` 仍无法退休新帧”，在同台 Cezanne 实机（`1002:1638`、VCN `0x20002`、macOS 26.7.3 `Build 25G342`）构建了可复现压测工具并连续完成了四轮递进式硬件实证。

### 6.1 实机复现条件与常规稳定性基线

- **常规/高并发场景 0 故障**：
  - 90 轮 4K 解码 + 5,220 帧 `2560x1600 EncLLQ` 并发压测：**0 页错误、0 TDR**；
  - 150 轮常规解码中途退出（`--mid-kill`）：**0 页错误、0 TDR**；
  - 29 次直接 `killall -9 VTDecoderXPCService`（走 `IOUserClient::clientClose` 正常排空）：**0 页错误、0 TDR**；
  - 55 轮纯 4 路解码强退无编码并发：**0 页错误、0 TDR**。
- **稳定复现路径（`--race-kill` + `EncLLQ`）**：
  - 4–6 个并发 4K 解码客户端在帧提交中途直接调用 `_exit(0)`（保持 `VTDecoderXPCService` 进程存活，绕过正常关闭排空），同时并发 `2560x1600 EncLLQ` 编码；
  - 约 **13–36 轮（22–40 秒）** 即可 100% 稳定触发与 12-15 完全一致的 **`MMHUB VM Protection Fault (Client 0x1D = VCNU, VMID = 3)`**。

### 6.2 `AMDRadeonX5000HWLibs` / `AMDRadeonX6000` 实机反汇编关键映射（macOS 26.7.3 `Build 25G342`）

本节记录从 `/System/Library/KernelCollections/SystemKernelExtensions.kc` 实时反汇编核验的全部核心符号、偏移与寄存器布局（`AMDRadeonX5000HWLibs` 映像基址 `0x4582000`），供后续排查直接复用：

1. **TDR 完整调用链**：
   - `_vcn_queue_reset`（`0x46041be`）：置位 `ctx->flags |= 0x10`（`FlagInReset`）→ 调用 `_vcn_stop_queue`（`0x4603fce`）。
   - `_vcn_stop_queue`（`0x4603fce`）：**先**调用 `_queue_decode_2_0_hw_reset_ring`（`0x460c139`，清零 `DecRptr`/`DecWptr`/`fw[0x34]`/`Scratch9`），**再**在 `active_queue_count == 0` 时调用 `_engine_uninitialize`（`0x4603860`）→ `_engine_2_0_dpg_uninitialize`（`0x460b4a5`）。
   - `_engine_2_0_dpg_uninitialize`（`0x460b4a5`）：`IN_RESET=1` 时跳过空闲等待，清除 `UVD_POWER_STATUS (0x04)` 的 bit 2（`UVD_PG_MODE`），然后调用 Apple 的空桩 `cgs->pmRequestPower(0)`；**不执行** UMC 仲裁停机、VCPU 停时钟或 PGFSM 断电。
   - `_engine_2_0_dpg_secure_initialize`（`0x460b392`）：调用空桩 `cgs->pmRequestPower(1)` → 写 `fw_shared[0x38] = 1` → 清除间接寄存器 `0x900c784` bit 0 → 调用 `_engine_2_0_enable_power_gating`（`0x460a479`）→ 写 `0x04 |= 0x104`（使能 DPG）→ 写 `0x269 |= 0x10000` → 构造 DPG SRAM 并经 `_engine_vcn_submit_sram` 提交 PSP。
   - `_engine_2_0_static_uninitialize`（`0x460a22e`）：顺序为 `0x1FD |= 0x100`（停 UMC 仲裁）→ `0x258 &= ~0x200`（停 VCPU 时钟）→ 写 `0x260`（`UVD_SOFT_RESET`，Cezanne 上被 PSP 锁定为 `0xFFFFFFFF`）→ `0x26F = 0`（清 `UVD_STATUS`）→ `_engine_2_0_enable_clock_gating`（`0x460a3dc`，写 `0x1EC`/`0x5A6`）→ `_engine_2_0_enable_power_gating`（`0x460a479`，置 `0x04` 低位为 `1`、写 `0x00 = 0x000AAAAA`、调 `_vcn_wait_on_reg_read` `0x4602584` 等待 `0x01`，超时 `0x1388 = 5000 us`）→ `cgs->pmRequestPower(0)`。
   - **Fence 帧布局交叉核验**：反汇编 `AMDRadeonX6000_AMDVCN2DecChannel`（`0xbe4bef6`/`0xbe4be3e`/`0xbe4c3d8`）与 `AMDVCN2EncChannel`（`0xbe4af46`/`0xbe4ae8a`/`0xbe4b380`）证实，`VCNRecovery::submitFence()` 与 Apple 原生 Fence 帧格式 **100% 逐字节一致**。
2. **关键结构体与寄存器偏移（均经实机验证）**：
   - **VCN 引擎上下文**：`engine + 0x10 = ctx`；`ctx + 0x00 = flags`（`0x08 = PG_EN`，`0x10 = IN_RESET`）；`ctx + 0x268 = ipVersion`（Cezanne 为 `0x20002`）；`ctx + 0x35C = dpgPaused`；`ctx + 0x388 = fw_shared`（`+0x00 present`、`+0x04 pagefault_status`、`+0x30 rptr`、`+0x34 wptr`、`+0x38 reset_flags`）。
   - **Decode 队列对象**：`queue + 0x08 = engine`；`queue + 0x28 = ringAddr`；`queue + 0x50 = swIdx`。
   - **VCN 2.0 寄存器（`block = 1`）**：`0x00 UVD_PGFSM_CONFIG`、`0x01 UVD_PGFSM_READ_STATUS`、`0x04 UVD_POWER_STATUS`、`0x14 DPG_PAUSE`、`0x16 SCRATCH9`、`0x3B CONTEXT_BUSY`、`0x1FD UVD_LMI_CTRL2`、`0x258 UVD_VCPU_CNTL`、`0x260 UVD_SOFT_RESET`、`0x264/0x265 DecRptr/DecWptr`、`0x269 DecCntl`（DPG 模式下 `0x11010110` 含 `RB_NO_FETCH=1` 属正常，与 Linux `vcn_v2_0.c` 一致）、`0x26F UVD_STATUS`、`0x5E4/0x5E5 EncLlqRptr/Wptr`、`0x628/0x629 DecBarHi/Lo`。
   - **PowerPlay / SMU 接口**：`_internal_cgs_read_register`（`0x46023cf`）、`_internal_cgs_write_register`（`0x46023aa`）、`_PECI_LockPowerPlayOnly`（`0x4652135`）、`_PECI_UnlockPowerPlayOnly`（`0x4652144`）、`_PHM_PowerGateVCN`（`0x46431d6`）、`_PhwRenoir_PowerGateVCN`（`0x478425b`）、`_PHM_SetDPGModeVCN`（`0x4649ccc`）；`hwmgr + 0x00 = peci`、`+0xA0 = backendData`、`+0x1328 = powerGateBackend`、`backendData + 0x3CC = dpg_mode`、`+0x3D0 = gated`。

### 6.3 四轮硬件实验与实测寄存器证据

| 轮次 | 实验假设与实现 | 实机采集到的关键硬件寄存器 / 状态 | 结论 |
| :--- | :--- | :--- | :--- |
| **实验 1（基线只读抓拍）** | 挂载只读寄存器抓取钩子，观测 Apple 原生 `_engine_2_0_dpg_uninitialize` / `_engine_2_0_pause_dpg` 前后状态 | `1stPrePgfsm = 0xAAAAAF`、`1stPreSoftReset = 0xFFFFFFFF`（**`UVD_SOFT_RESET 0x260` 被 PSP 锁定不可写**）、`fw_shared[0x30] = 0`；Apple 的 `cgs->pmRequestPower` 为空桩 | 证伪“写 `UVD_SOFT_RESET`”和“`fw_shared[0x30]` 残留”假设；暴露 macOS TDR 从未向 SMU 下发 VCN 断电消息 |
| **实验 2（SMU `0x0B/0x0C` `param=1` + 重置前环指针抓拍）** | 在 `PECI_LockPowerPlayOnly` 保护下，于 TDR 期间调用 `PHM_PowerGateVCN` 发送 SMU `PowerDownVcn(0x0B)` → `PowerUpVcn(0x0C)`（`dpg_mode=1`）；并在 `_queue_decode_2_0_hw_reset_ring` 清零寄存器**之前**抓拍环指针 | 17/17 次 SMU 调用返回 `OK (1)`（`Fail = 0`、无死锁）。TDR #2 复位前实测：`DecBar = 0x000000FF_BFCEF000 == RingAddr`、`SwIdx = 20`、`DecWptr = 0x500`（Doorbell 已达硬件）、`FwWptr = Scratch9 = 0x80000500`、`EncLlqRptr == EncLlqWptr = 0x20`，但 **`DecRptr = 0x0`、`FwRptr = 0x0`** | 证伪“Ring 地址/Doorbell 损坏”与“SMU `param=1` 即可恢复”；证明 `VCN0Dec` 根本未从 Ring 取指 1 个 dword |
| **实验 3（SMU `param=0` 对齐 Linux `renoir_ppt.c` + `fw_shared` 锁存检查）** | 临时将 `dpg_mode` 置 `0` 下发 SMU `PowerDownVcn(0)` → `PowerUpVcn(0)`（与 Linux `renoir_dpm_set_vcn_enable` 完全一致），并增抓 `fw_shared[0x04/0x08/0x38]` | `fw_shared[0x04]`（`pagefault_status`）、`[0x08]`、`[0x38]` 恒为 `0`；SMU `0x0B(0)/0x0C(0)` 返回 `OK (1)`，使 `VCPU_CNTL` 从 `0xFF80200` 复位至 `0xFF20200`、`1stPostUvdStatus = 2 (IDLE)`；但调用 SMU 时 PGFSM Tile 仍通电（`0xAAAAA0`、`UvdStatus = 0x66`），复位后新提交再次卡死于 `DecRptr = 0`、`UvdStatus = 0x26` | 证伪“`fw_shared` 故障标志锁存”与“仅 SMU `param=0` 即可恢复” |
| **实验 4（方案 A：完整静态下电 + PGFSM 全 Tile 物理断电 + SMU `0x0B(0)/0x0C(0)`）** | 在 `origDpgUninit` 清除 `UVD_PG_MODE` 之后、SMU `PowerDownVcn(0)` 之前，按 `_engine_2_0_static_uninitialize`（`0x460a22e`）顺序执行：`UVD_LMI_CTRL2 (0x1FD) |= 0x100` → `UVD_VCPU_CNTL (0x258) &= ~0x200` → `UVD_STATUS (0x26F) = 0` → `_engine_2_0_enable_clock_gating` → `_engine_2_0_enable_power_gating`（`UVD_PGFSM_CONFIG = 0x000AAAAA`）→ SMU `0x0B(0)` → `0x0C(0)` → PSP DPG SRAM 重载 | 10/10 实测 SMU 下电前：**`PreSmuPgfsm = 0xAAAAAA`、`PreSmuPwr = 0x901`、`PreSmuLmi2 = 0xDEADBEEF`**（100% 证实 10 个 VCN Tile 已彻底物理断电）；SMU `0x0B(0)/0x0C(0)` 10/10 返回 `OK (1)`，重载后 `PostUvdStatus = 2 (IDLE)`、`PostPgfsm = 0xAAAAA0`；然而下一笔正常解码提交（`DecWptr = 0x3C0`、`FwWptr = Scratch9 = 0x800003C0`）仍立即锁死在 **`DecRptr = 0x0`、`FwRptr = 0x0`、`UvdStatus = 0x26`** | **决定性硬件定论**：即便把 VCN 2.0.2 全部 Tile 物理断电至 `0xDEADBEEF` 再经 SMU 完整上电和 PSP 重载，`VCNU (0x1D)` MMHUB VM Fault 后的总线/引擎锁死态仍无法被单 IP 复位清除 |

**已被 100% 实机证伪、后续无需重试的假设清单**：
1. 写 `UVD_SOFT_RESET (0x260)`（Cezanne 上被 PSP 锁定恒读 `0xFFFFFFFF`）；
2. 清零 `fw_shared[0x30]` 或 `fw_shared[0x04]`（实测均为 `0`）；
3. `UVD_RBC_RB_CNTL = 0x11010110`（DPG 模式下 `RB_NO_FETCH=1` 正常）或 `DecBar`/Doorbell 失配（实测 `DecBar == RingAddr` 且 `DecWptr` 已送达）；
4. `dpg_mode` 不一致（实测始终为 `1`）；
5. 仅补发 SMU `PowerDownVcn/PowerUpVcn`（无论 `param=1` 或 `param=0`）；
6. 静态停 UMC/VCPU + 时钟门控 + PGFSM 全 Tile 物理断电（`0xDEADBEEF`）+ SMU `0x0B(0)/0x0C(0)` + PSP DPG SRAM 重载。

### 6.4 工程调试与实机验证规范（经验沉淀）

- **高频采集必须使用 `ioreg -r -d 1 -w0 -n IGPU`**：避免全树 `ioreg -l` 在 GPU TDR 期间争抢 IORegistry 全局锁导致采集卡死或误伤 `WindowServer`。
- **Tile 断电寄存器访问防护**：`PGFSM = 0xAAAAAF` / `0xAAAAAA` 时，VCN Tile 内部寄存器（`0x1FD`/`0x258`/`0x26F`）读出为 `0xDEADBEEF`，写任何 Tile 寄存器前必须先判定 `lmiCtrl2 != 0xDEADBEEF`。
- **新构建唯一标记核验**：每次替换 EFI kext 重启后，先在 `ioreg` 核验本次构建独有的状态键（而非仅凭时间戳），彻底杜绝跑在旧版 kext 上得出错误结论。

### 6.5 当前收敛状态与唯一后续根治方向

1. **已解决（保留在 `cd1214c` 生产基线，EFI 已恢复纯净版）**：
   - 保留 4 项经过实机验证的有效修复：`MMHubReadbackFix`、X6000→X5000 `waitForTimestamp` 跨驱动桥接、多队列联合复位 `ResetGroup`、`SubmitFlagSkipIB`/`SubmitFlagReplay` Fence-Only 重放；
   - 彻底撤回全部实验性 SMU / StaticPG / RegTrace 补丁并移除 `-NRedVCNPowerTrace`，不引入任何无效兜底或额外 `boot-args`；
   - 常规高并发编解码与正常退出/强杀场景实测均 **0 故障**。
2. **未解决的硬件边界**：
   - Cezanne（`1002:1638`，VCN 2.0.2）在 `VCNU (0x1D)` 触发 MMHUB VM Protection Fault 后，单 IP 复位物理上无法恢复（与 Linux 主线 `amdgpu` 一致：Linux 对 VCN 2.0 挂起直接升级整卡 `MODE2` ASIC Reset，而 macOS 对单通道 VCN TDR 不提供 `MODE2` 复位）。
3. **唯一尚未探索的真根治方向（事前防触发）**：
   - 既然“事后单引擎复位”已证伪，若后续仍需彻底消除极端多路解码客户端强退（`--race-kill`）触发 `VCNU (0x1D)` 页错误，唯一方向是在**事前阻止页表/缓冲被提前释放**：即先只读反汇编 `AMDRadeonX5000_AMDAccelTask::freeAllGPUMappings`、`AMDGFX9VMM::releaseVMID` 与 `AMDRadeonX6000_AMDAccelVideoContext` / `IOAccelResource` 销毁路径，核清内核锁顺序后，仅对持有在途 VCN 帧的任务做有界超时同步，再用本节的 20 秒必现压测验证能否将 `VCNU (0x1D)` 页错误降至 `0`。
