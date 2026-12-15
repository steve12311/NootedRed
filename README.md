> [!WARNING]
> 本分支的新增修改内容由 **Vibe Coding** 生成，已在作者本机（Lenovo Yoga 14s ACH 2021 / AMD Ryzen 7 5800H / macOS 26.7.3）实际验证通过。使用前请务必备份你的 EFI，风险自负。
>
> This fork's modifications were generated via **Vibe Coding** and have been verified on the author's machine (AMD Ryzen 7 5800H / macOS 26.7.3). Back up your EFI before use.

## Fork Modifications / 本分支改动说明

本仓库基于 [`steve12311/NootedRed`](https://github.com/steve12311/NootedRed)（`v1.0.0-pre-release.2` / `cae601b`），在 AMD Ryzen 5000 系核显（Cezanne / DCN 2.1 / VCN 2.0，macOS 26.7.3）实机验证的基础上，补充了 **VCN2 MMHUB 页错误源头修复 + 多队列联合复位兜底** 与 **APU 外接 HDMI/DP 音频修复**，以及对应的 live KernelCollection ABI / 单元测试工具。

---

### 1. VCN2 MMHUB 页错误源头根治与多队列联合复位修复（`NootedRed/VCN.cpp`）

#### 1.1 完整根因分析（4 层因果链）

在 AMD Cezanne APU（macOS 26.7.3）上，开启硬件编解码（尤其是远程桌面、多路 VideoToolbox 并发、息屏或上下文切换）时偶发 GPU 每 ~7 秒无限重启，并在 120 秒后触发 `WindowServer` 看门狗超时内核 Panic。经诊断日志审计、内核反汇编与实机硬件寄存器实验，确认其由以下 4 层问题叠加导致：

1. **源头触发：`AMDRadeonX5000` 对 `MMHUB` 省略了 `VM_INVALIDATE_ENGx_REQ` 写后回读屏障**
   - 历史 `.gpuRestart` 日志中所有 `VCN0Dec` 崩溃均呈现一致的毫秒级时序：`TaskCreation`（分配 VMID）→ `PSPEvent`（VCN2 DPG 冷启动）→ 约 1 ms 后提交首个 `VCN0Dec` 任务 → `MMHUB` 报告 `Memory Client ID = 29 (0x1D = VCNU)` 的 `VALID, READ/WRITE, NACK` 页错误。
   - 反汇编 `AMDRadeonX5000` 发现，苹果驱动只给 `GFXHUB` 保留了写入 `REQ` 后的回读屏障（posted-write barrier），却在 `MMHUB` 路径跳过了回读：
     - **CPU MMIO 路径**（`AMDGFX9VMM::programAndInvalidateVM + 0xD6`）：仅在 `hubType == 0`（`GFXHUB`）时执行 `regIf->readReg32(REQ)`，`hubType == 1`（`MMHUB`）通过 `75 0F` 直接跳过回读并立即轮询 `ENG5_ACK`。
     - **SDMA0 异步路径**（`AMDGFX9SDMAChannel::initializeVMInvalidateFrame`）：`GFXHUB` 模板（`+0x440`）包含 6 DWORD 的 `SDMA_OP_POLL_REGMEM (func = ALWAYS)` 回读 `ENG6_REQ`，但 `MMHUB` 模板（`+0x640`）被直接替换成 **`SDMA_OP_NOP (0x00050000)`**，导致 `writeVMProgramPacket`（VMID 分配）和 `writeVMInvalidateCommand`（页表映射/刷 TLB）两条异步路径均无回读屏障。
   - 由于 MMIO / `SDMA_OP_SRBM_WRITE` 属于 posted write，且 `MMHUB` 的 `ENGx_ACK` 硬件位在刷新完成后会**锁存保持为 `1`**（直到新 `REQ` 真正抵达 `MMHUB` 硬件后才清零再重新置 `1`），缺少回读屏障会使 `POLL_REGMEM(ENG6_ACK)` 在 `PT_BASE` / `REQ` 尚未落盘前读到**残留旧 `1`**，误判 TLB 刷新完成并提前放行 `VCN0Dec`，从而触发 `VCNU` 页错误。

2. **原版驱动恢复缺陷**
   - 原版 `AMDRadeonX5000` 缺少 VCN 页错误通知路径；`AMDRadeonX5000HWLibs::_vcn_queue_reset` 在 TDR 路径仅调用 `_vcn_stop_queue` 即返回成功，未重新初始化硬件，也未重新开启 timestamp 中断。
   - X5000 对肇事任务执行 `SKIP_IB`（`flags & 2` 或 `ibSize == 0`）重放时，原版 `AMDVCN2DecChannel` / `AMDVCN2EncChannel::commitIndirectCommandBuffer` 会向硬件提交畸形帧，导致持续卡死。

3. **多队列并发下的单队列“假复位”死循环**
   - 反汇编 `AMDRadeonX5000HWLibs::_vcn_stop_queue` 发现，非 SRIOV APU 上只要 `*engine->active_queue_count != 0`，函数就会直接 `return 0` **跳过 `_engine_uninitialize`**（真正的硬件下电/复位入口）；随后 `_vcn_start_queue` 检测到 `initialized & 1 == 1` 又会**跳过 `_engine_initialize`**。
   - 而 `AMDRadeonX6000_AMDVCNHWEngine::startQueue` 一旦开启任意硬编（例如远程桌面拉起 `VTEncoderXPCService`），便会同时启动 **`VCN0Enc` + `VCN0EncLLQ`**（`active_queue_count = 2`；叠加硬解 `VCN0Dec` 时为 `3`）。
   - 因此仅复位出错的单条队列时，引用计数只从 `3 → 2`（或 `2 → 1`），永远不会归 `0`——硬件从未真正重置，重放的 fence 永远无法完成，进入约 7 秒一次的无限 GPU Reset 循环。

4. **锁死全局互斥锁引发 120s Watchdog Panic**
   - 在 `userspace_watchdog_timeout.spin` 中可见，`VTEncoderXPCService` 退出清理时在 `removeContext → finishStamp → restart_channel → resetHardwareAndReplay → waitForTimestamp → pollWait` 内持续持有 IOAccelerator 全局互斥锁并陷入 7 秒无限重试。
   - `WindowServer` 主线程（`new_resource`）、HIDEvents、`AMDAccelEventMachine`、`IOServiceTerminateThread` 全部阻塞在该锁上，120 秒后触发 `watchdogd` 内核 Panic。

#### 1.2 排查与真机硬件寄存器验证

围绕 `MMHUB` 触发源头，我们在实机上部署了只读 MMIO 寄存器探针，对 3 个候选猜想进行了实测证伪/证实（验证完成后已移除全部临时探针）：

| 猜想 | 结论 | 真机硬件实测数据 |
| :--- | :--- | :--- |
| **猜想 1**：`MMHUB` 缺少 `REQ` 回读屏障 + `ENGx_ACK` 锁存旧 `1` 导致提前放行 | **100% 证实** | • `ENG5_ACK`（MMIO）：`138 / 139`（**99.3%**）在写入 `REQ` 前目标 VMID 位已锁存为 `1`<br>• `ENG6_ACK`（SDMA0）：`67 / 68`（**98.5%**）在 `assignVMID` 前有残留 `1`；运行 8 分钟内，精确命中**本次待分配 VMID 自身位已为 `1`** 达 `3` 次（VMID 复用直接命中窗口） |
| **猜想 2**：`MMHUB` 与 `GFXHUB` 的 TLB FlushType 不一致（Legacy vs Heavy） | **已排除** | 实测 `FlushTypes = 0`，Cezanne 上 `GFXHUB` 与 `MMHUB` 均为 Legacy (`0`) |
| **猜想 3**：`PSPEvent` 冷启动会清空 `MMHUB PT_BASE` | **已证伪** | 连续监测 `37` 次 VCN2 冷启动，`PT_BASE` 变化 `0` 次、归零 `0` 次 |

#### 1.3 双层闭环修复方案

所有补丁均采用 **fail-closed** 字节/符号校验策略（特征码或偏移不匹配时自动跳过，避免因未来 macOS 更新引发内核崩溃）：

1. **源头修复：补齐 `MMHUB` `REQ` 回读屏障（零热路径开销）**
   - **CPU MMIO 路径**：对 `AMDRadeonX5000_AMDGFX9VMM::programAndInvalidateVM + 0xD6` 执行 24 字节严格校验后，将 `+0xDD` 的条件跳转 `75 0F` 修补为 `90 90`，恢复对 `MMHUB` 的 `regIf->readReg32(ENG5_REQ)` 回读。
   - **SDMA0 路径**：在启动期 Hook `AMDRadeonX5000_AMDGFX9SDMAChannel::initializeVMInvalidateFrame` 虚表槽（`+0x370`），校验模板特征后将 `GFXHUB`（`+0x440`）的 6-DWORD `SDMA_OP_POLL_REGMEM (ALWAYS)` 回读包复制到 `MMHUB`（`+0x640`），并将目标寄存器偏移改写为 `MMHUB ENG6_REQ << 2`，一次性覆盖 VMID 分配与页表刷新两条 SDMA0 路径。
2. **兜底自愈：VCN2 多队列联合复位与 Fence-Only / 伴随重放拦截**
   - 校验原生 `stopQueue` 的 `decUsers` / `encUsers` 成员偏移，复位触发时将同 VCN2 引擎上所有活跃伴生队列（`VCN0Dec` / `VCN0Enc` / `VCN0EncLLQ`）成组停用，确保 `active_queue_count` 归 `0` 以触发真实的 `_engine_uninitialize` + `_engine_initialize`。
   - 清除 `MMHUB` 页错误并重新拉起所有被停用的队列，通过 `enableTimestampInterrupt` 重新使能时间戳中断，返回合并后的通道 `outMask` 给 X5000 同步重放。
   - 在 VCN2 Dec/Enc/EncLLQ 虚表的 `commitIndirectCommandBuffer` 拦截 `SKIP_IB`（`flags & 2` 或 `ibSize == 0`）重放帧，用模板尾部原生 NOP 覆盖 IB 槽、修补 fence 时间戳后仅提交完成包，彻底阻断肇事任务再次卡死。
   - **跨进程伴随重放拦截**：fail-closed 校验 `AMDRadeonX5000_AMDAccelChannel::replayBuffers` 的 `SubmitFlagReplay (0x20)` 与 `SubmitFlagSkipIB (0x02)` 字节特征后，在多队列联合复位后的 5 秒窗口内将伴随通道上带 `0x20` 的重放帧同样降级为 Fence-Only，打破双 PID 并发挂起时的“单 `culpritTask` 乒乓复位死循环”（正常新提交不带 `0x20`，不受影响）。
3. **跨驱动桥接与多上下文排空加固（2026-12-15 全面反汇编审计）**
   - **`waitForTimestamp` 跨驱动桥接**：`AMDRadeonX6000_AMDVCNHWEngine::setSuspendResumeState`（7 处休眠路径）与 `AMDAccelVideoContext::submitCPMsg` 会直接调用 `AMDRadeonX6000_AMDAccelChannel::waitForTimestamp`，而该函数对 `AMDGFX9Hardware` 存在 6 处虚表错位调用（如 `+0x3B0` 误调 `getASICHangState` 致空指针崩溃、`+0x2A0` 误调 `invalidateDevice`）。现将其按 `safeCast` 识别并转发回原生 X5000 `waitForTimestamp`。
   - **多路 VideoContext 并发拆解排空**：放宽 `VCNQueueDrain::waitForQueue` 的 `users != 1` 限制，使 ≥2 个视频上下文并发存在时拆解旧上下文也会先排空当前快照时间戳，避免 `freeAllGPUMappings` 抢先释放 VMID 导致 `VCNU` 页错误；同时将末用户 `TimestampChanged` 重试次数提升至有界 3 次。
   - 完整事故时间线、反汇编证据与安全项核验见 [docs/vcn2-incident-2026-12-15-audit.md](docs/vcn2-incident-2026-12-15-audit.md)。

#### 1.4 状态核验（`ioreg`）

运行 `ioreg -l | grep -E "NRedMMHub|NRedVCN"` 可确认全部状态：
- `NRedMMHubReadbackFix = 3`（bit 0 = MMIO 回读屏障已生效，bit 1 = SDMA0 模板回读屏障已生效）
- `NRedVCNResetFix = 1`、`NRedVCNResetGroupReady = 1`、`NRedVCNFenceReplayFix = 1`
- `NRedVCNWaitBridge = 1`、`NRedVCNReplayFlagVerified = 1`
- 运行时统计：`NRedVCNResets`、`NRedVCNResetGroupCount`、`NRedVCNFaultCount`、`NRedVCNWaitBridgeCalls`、`NRedVCNFenceReplayDec`、`NRedVCNFenceReplayEnc`、`NRedVCNGroupReplaySkipped`（正常长期运行应保持异常计数为 `0`）

---

### 2. AMD APU 外接 HDMI / DP 音频无声根治（`NootedRed/X6000FB.hpp`、`NootedRed/X6000FB.cpp`）
- **根因**：AMD APU 核显（Renoir / Lucienne / Cezanne / Barcelo / Raven / Picasso）硬件仅提供 2～3 个有效 Azalia 音频端点，而外接显示器（尤其是 USB-C / DP 转接输出）常分配在高编号 DIG（如 `DIG3`）。AMD DC 会动态把真实端点（如 `aud = 0` / `Pin 0x03`）接入 `DIG3`，但苹果 `AMDRadeonX6000Framebuffer::reportCapabilities_LinkInfo` 仍按 6 端点独立显卡逻辑，将静态 DIG 编号查表为不存在的幽灵节点（如 `<00010900>` / `Pin 0x09`）上报给 `AppleGFXHDA`，造成音频流全部灌入空节点而无声。
- **修复**：
  - Hook `resource_map_pool_resources` 与导出符号 `AMDRadeonX6000_AmdRadeonFramebuffer::reportCapabilities_LinkInfo`，实时记录 DC 实际分配的 `DIG (enc) → Azalia (aud)` 映射，并将外接显示器的 `audio-codec-info` 动态修正为真实硬件端点（自动跳过 `connector-type == 2` 的内置 eDP 屏幕）。
  - 增加 CEA-861 EDID 音频信息兜底解析，并在显示器 EDID 明确支持音频时解除部分主动 DP→HDMI 转接器触发的 `converter_disable_audio` 误屏蔽。
  - 特征码校验采用 fail-closed 策略（若未来 macOS 升级导致内核偏移变化则自动跳过，不影响开机与显卡稳定）。
- **状态核验（`ioreg`）**：`NRedAudioFix = 2`（`2` = 完整生效，`1` = 部分生效，`0` = 自动跳过）。
- **启动参数开关**：如需临时关闭音频修复，可添加 boot-arg `-NRedNoAudioFix`。

### 3. 构建与验证脚本
- `tools/build_standalone_kext.py`：本地独立编译 Release 版 `NootedRed.kext`。
- `tools/test_vcn_reset_fix.py`、`tools/test_audio_fix.py`：针对本机 live KernelCollection 的 ABI 校验与单元测试。

---

# NootedRed ![GitHub Workflow Status](https://img.shields.io/github/actions/workflow/status/ChefKissInc/NootedRed/main.yml?branch=master&logo=github&style=for-the-badge) [![Release Badge](https://img.shields.io/github/v/release/ChefKissInc/NootedRed?include_prereleases&style=for-the-badge&sort=semver&color=blue)](https://github.com/ChefKissInc/NootedRed/releases) [![Downloads Badge](https://img.shields.io/github/downloads/ChefKissInc/NootedRed/total?style=for-the-badge)](https://github.com/ChefKissInc/NootedRed/releases/latest) ![Written by humans, not AI](https://img.shields.io/badge/written_by_humans-not_ai-blue?style=for-the-badge)

> [!CAUTION]
> Use of Artificial Intelligence / Large Language Models on this repository, its copies or derived works is explicitly forbidden.
>
> This includes, but is not limited to, training, analysis, or modification.

> [!CAUTION]
> Please consider donating: donations help me stay alive and pay costs; if the Hackintosh projects don't receive funding, I will (have to) stop working on them.
>
> PayPal or credit/debit card: https://ko-fi.com/chefkiss
>
> BTC: `bc1qgu56kptepex2csuzl5nhzc4vxuj8c6ggjzhcem`
>
> SOL: `4PJU3iB5rimN9BNcpzduvmTnptJyedZiAd23so33SAdi`
>
> ETH: `0x038A25849c23Bc5A736484351a8B6Ad71bC46676`

The macOS kernel extension for GPU bug fixes, QoL improvements, and extended hardware support.

“NootedRed” is provided "as is", without warranty of any kind, express or implied, including but not limited to the warranties of merchantability, fitness for a particular purpose and noninfringement.

By using this software, you acknowledge that you are solely responsible for how you use it. The “NootedRed” project team is not responsible for any damage, legal issues, data loss, or other consequences arising from its use.

The “NootedRed” project is intended for lawful purposes only. Users are responsible for complying with all applicable laws, licenses, and agreements, including copyright, trademark, and End User License Agreements (EULAs).

The “NootedRed” project team does not condone or support piracy, copyright infringement, or any illegal activity.

The “NootedRed” project is Copyright © 2022-2026 ChefKiss. The “NootedRed” project is licensed under the `Thou Shalt Not Profit License version 1.5`. See `LICENSE`.

> [!WARNING]
> This project is under active research and development; There will be crashes here and there, as the project is glue between the existing buggy AMD drivers.
>
> See repository issues and [our site](https://chefkiss.dev/applehax/nootedred) for more information.
