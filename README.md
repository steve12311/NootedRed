> [!WARNING]
> 本分支的新增修改内容由 **Vibe Coding** 生成，已在作者本机（Lenovo Yoga 14s ACH 2021 / AMD Ryzen 7 5800H / macOS 26.7.3）实际验证通过。使用前请务必备份你的 EFI，风险自负。
>
> This fork's modifications were generated via **Vibe Coding** and have been verified on the author's machine (AMD Ryzen 7 5800H / macOS 26.7.3). Back up your EFI before use.

## Fork Modifications / 本分支改动说明

本仓库基于 [`steve12311/NootedRed`](https://github.com/steve12311/NootedRed)（`v1.0.0-pre-release.2` / `cae601b`），在 AMD Ryzen 5000 系核显（Cezanne / DCN 2.1，macOS 26.7.3）实机验证的基础上，补充了两项底层根治修复与对应的 ABI/单元测试工具：

### 1. VCN2 硬件编解码卡死恢复与多队列联合复位修复（`NootedRed/VCN.cpp`）
- **问题**：合盖/开盖、休眠唤醒或编解码并发期间，VCN2 队列偶发卡死并反复重放陈旧任务，导致 GPU 每 ~7 秒进入一次无限重启循环，最终触发 `WindowServer` 看门狗崩溃/黑屏；同时由于 `AMDRadeonX5000HWLibs::_vcn_stop_queue` 仅在 `active_queue_count == 0` 时执行硬件级 `_engine_uninitialize`，当解码与编码（或编码双队列 `Enc` + `EncLLQ`）并发活跃时，单队列复位无法让 VCN2 真正掉电重建。
- **修复**：完善 VCN2 重置恢复流程，基于校验后的原生 `stopQueue` `decUsers`/`encUsers` 偏移对同引擎全部活跃伴随环执行联合停用/重启并合并 `outMask` 同步重放通道，同时在恢复阶段改为仅回放 fence 完成包（fence-only replay），避免陈旧任务再次诱发挂死。
- **状态核验（`ioreg`）**：`NRedVCNResetFix = 1`、`NRedVCNResetGroupReady = 1`、`NRedVCNFenceReplayFix = 1`。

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
