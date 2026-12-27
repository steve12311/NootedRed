# 修复功能启动参数

功能启动参数如下。

| 参数 | 功能 | 省略时 |
| --- | --- | --- |
| `-NRedDisplayFix` | 原生 RB+ 双源混合、Metal 与 OpenGL 拓扑、共享 SRD 同步 | 显示修复全部关闭 |
| `-NRedVideoFix` | VCN 硬件视频加速，包含 VP9 硬解及现有解码和编码路径 | VCN 桥接关闭 |
| `-NRedNoAudioFix` | 禁用外接音频端点修正、原生配置表扩展和 HDMI 唤醒音频恢复，保留原有 APU 音频兼容路径 | macOS 14、15、26 默认按驱动核验结果启用 |
| `-NRedNoHDMIWakeFix` | 仅关闭 HDMI 唤醒后的音频恢复 | macOS 15 正常启动时，仅对 Renoir `1002:1636` 修订 `0xd8` 核验并启用 |
| `-NRedDPDelay` | 请求在 DP 接收端电源切换完成后等待 250 ms | macOS 15 正常启动时，默认对 Renoir `1002:1636` 修订 `0xd8` 请求此延迟 |
| `-NRedNoDPDelay` | 禁用 DP 接收端电源延迟，优先于 `-NRedDPDelay` | 按 GPU 型号、PCI 修订和系统版本选择 |
| `-NRedNoEDIDOverride` | 禁用 `DeviceProperties` 按端口 EDID 覆盖（`AAPL00..05,override-no-connect`） | macOS 14、15、26 检测到有效端口属性时启用 |
| `NRedECFix` | `0` 指定 AMD，`1` 按固件报告选择，`2` 请求强制切到 EC | 自动选择，与 `1` 相同 |
| `-NRedUMA` | 动态核验内核驱动与 Metal ABI 后，启用核显的共享内存预算和 Metal UMA 属性 | 使用原驱动的预算和属性 |

启用显示和视频修复，背光自动选择后端时，使用以下参数。

```text
-NRedDisplayFix -NRedVideoFix
```

已有的 `NRedECFix=1` 可以保留。省略参数或设置为 `1` 时，驱动仅在内屏就绪、WMI 接口匹配、
固件报告 EC 来源且亮度量程有效时使用 EC，其余情况使用 AMD。自动模式不切换固件控制来源。
需要禁用 EC 探测时，请显式设置 `NRedECFix=0`。无效数值也会禁用 EC 探测。

`NRedECFix=2` 会先请求固件切换到 EC，再检查调用结果、来源和量程。
部分固件固定返回 EC 来源，单凭返回值无法确认切换是否生效。详见 [背光实现](ec-backlight-rewrite.md)。

在 macOS 14、15、26 上，`-NRedDisplayFix` 启用原生 RB+ 双源混合、Metal 和 OpenGL 的拓扑修正，以及共享 SRD 同步。

Metal 和 OpenGL 在硬件信息初始化时采用当前核显的物理 SE 数。原生代码据此计算总 CU，Metal Scratch 分配读取初始化后的拓扑。可在 IORegistry 检查 `NRedRBPlusABIRevision`、`NRedMetalTopologyApplied` 和 `NRedOpenGLTopologyApplied`。

移除对应参数并重启可单独关闭显示或视频修复，背光选择与这两项相互独立。
UMA 可单独启用。参考构建、状态值和实机验证见 [动态 UMA](uma.md)。
共享缓存解析位置缓存（FVRC）默认启用，无需添加 `-NRedFVRC`。
`-NRedNoFVRC` 可关闭该缓存并回退完整扫描，不改变显示／视频修复开关。
映射身份使用短 VM 查询，保留共享对象、COW、完整函数及引用核验；不统计共享区域的驻留页。
`NRedFVRCEnabled=1` 和 `NRedFVRCCacheReady=1` 表示缓存策略及存储已启用，
实际复用可检查 `NRedFVRCDisplayHot`、`NRedFVRCDecodeHot`、`NRedFVRCGuardHot`。
这些 `*Hot` 只反映最近一次解析；命中率以 `NRedFVRCHotTotal` 增量为准，
映射检查结果见 `NRedFVRCMappingReject`。

共享缓存补丁默认仅跳过精确白名单中的基础系统命令，并额外核验直接依赖；未知程序和工具链保持补丁，
应用和 WindowServer 始终补丁。`-NRedPatchAllProcs` 关闭该过滤，所有进程照常补丁；
判定规则与诊断见 [进程过滤与 FVRC 复用](process-filter-fvrc.md)。

以下诊断参数默认关闭，只用于测量，不改变补丁或电源行为：

| 参数 | 作用 | 结果 |
| --- | --- | --- |
| `-NRedPhaseTiming` | 共享缓存补丁分阶段计时 | `NRedPhase<阶段>AvgUs/MaxUs/Samples` |
| `-NRedRejectTrace` | 记录前 32 次被拒绝的共享缓存（pid、名称、基址、UUID） | `dmesg` |
| `-NRedVCNPowerTrace` | 统计 PowerPlay 对 VCN 的关断／开启请求，原函数照常执行 | `NRedVCNPG*` |

在 macOS 14、15、26 的 Renoir、Cezanne 和 Barcelo 核显上，`-NRedVideoFix` 同时请求
MMHUB 回读、VCN2 联合复位和仅提交 Fence 的重放。各项单独核验，可用以下参数做对照测试。

| 参数 | 作用 |
| --- | --- |
| `-NRedMMHubFix` | 单独启用 X5000 的 MMIO 和 SDMA 回读，无需开启 VCN 桥接 |
| `-NRedNoMMHubFix` | 关闭两条回读路径，优先于上述两种启用方式 |
| `-NRedNoVCNResetFix` | 保留原生复位流程，不影响 Fence 重放 |
| `-NRedNoVCNFenceReplay` | 保留原生提交路径，不影响联合复位 |

安装状态和故障计数见 [VCN 诊断与回退](vcn.md#诊断与回退)。

VCN2 正常启停始终使用原生 `initHardware`、`stopQueue` 和 `releaseHardware`，不受 MMHUB 回读状态影响。
联合复位和仅 Fence 重放只处理出错后仍需恢复的队列和提交。

启用 `-NRedVideoFix` 后，支持的 VCN 2.2 核显默认启用 VP9 硬解。Profile 0（8 位）输出 NV12，
Profile 2（10 位）输出 P010，最大分辨率为 4096×4096。
Darwin 23/24/25 共用动态核验和 COW 事务。后端核验完整函数、外部引用、数据节、构造函数及虚函数槽位。
后端成功安装并恢复 RX 后，才发布 `IOGVAXDecode`、`IOGVAVP9Decode` 和 `IOGVAVP9DecodeCapabilities`。
核验或安装失败会撤回已发布的能力。

- `NRedVP9Probe` 为 1 表示已发布，为 0 表示属性写入失败，为 2 表示后端或 VCN 尚未就绪。
- `NRedVP9State` 为 1 表示已启用，为 2 表示缓存已核验，为 3 表示核验失败，为 4 表示写入失败，为 6 表示内存不足。
  实际安装另查 `NRedVP9Applied`／`NRedVP9Already`。参考缓存与验证方法见 [VP9 动态适配与验收](vp9-dynamic.md)。

`NRedVCNPGGated=1` 表示 VCN 当前已由 PowerPlay（`PhwRenoir_PowerGateVCN`，SMU 消息 `0xB`/`0xC`）关断；
计数在下一次进程启动时发布到 ioreg。Darwin 23/24 仅记录请求和返回值，
不读取未核验的 PowerPlay 对象布局；实际后端和关断状态显示为 Unknown。

插件全局关闭 `-NRedOff`、调试参数及上游的 `AMDBacklight` 设置不在本次更名范围内；
`AMDBacklight=0` 仍会阻止 EC 服务启动。

诊断属性仍沿用模块名，例如 `NRedVCN*`、`NRedMetalTopology*`、`NRedSrdShared*`、`NRedECBacklight` 服务。
`Enabled` 仅表示已注册；确认实际补丁写入还需检查 `Applied`／`WindowServerApplied`。

## 按端口 EDID 覆盖

通过核显的 `DeviceProperties` 配置 [EDID 覆盖](display-edid-override.md)，无需启用 `-NRedDisplayFix` 或 `-NRedVideoFix`。

## 外接音频

外接 HDMI 和 DP 音频独立于显示、视频修复。端点分配、AppleGFXHDA 状态和验证步骤见[外接音频](display-audio.md)。

[Issue #26 的 DP 对照测试](https://github.com/steve12311/NootedRed/issues/26#issuecomment-8026744492)使用 1440p、59 Hz，关闭 VRR。
`NRedDPDelayApplied=1` 表示已安装接收端电源延迟。用 `-NRedNoDPDelay` 对照时，记录 S3 唤醒至画面恢复的耗时、DPCD 链路状态、断连次数和音频播放情况。

[Issue #26 的重连日志](https://github.com/steve12311/NootedRed/issues/26#issuecomment-8120418897)显示，HDMI 显示器重新匹配后，音频引擎可能仍然缺失。
驱动保留原生热插拔时序。在下一次控制器唤醒前，若原先连接 HDMI 的端口重新匹配显示器，驱动会检查 AppleGFXHDA 是否已关联音频引擎。
这项检查与 UMA 设置无关。追加 `-NRedNoHDMIWakeFix` 可单独关闭。

在 HDMI 1440p、120 Hz 下，分别使用 `-NRedDisplayFix -NRedVideoFix` 和追加 `-NRedUMA` 的配置复测多轮 S3。
每轮唤醒前后执行 `ioreg -lw0 | grep -E 'NRedHDMIWake|NRedUMA|AppleGFXHDAEngine'`，记录计数变化，确认显示器能播放声音，再实际拔插一次。

| IGPU 属性 | 含义 |
| --- | --- |
| `NRedHDMIWakeApplied` | 1 表示已安装核显控制器唤醒回调 |
| `NRedHDMIWakeAudio` | 1 表示 AppleGFXHDA 布局核验通过，已安装显示器匹配回调。两项均为 1 才能执行恢复 |
| `NRedHDMIWakeArmed` | 最近一次核显控制器唤醒时符合条件的端口位图，最低位对应 link 0 |
| `NRedHDMIWakeChecks` | 本次开机以来，重新匹配时缺少音频端点和引擎、已安排检查的次数 |
| `NRedHDMIWakeDrains` | 请求 AppleGFXHDA 处理积压通知的次数 |
| `NRedHDMIWakeReplays` | 原生队列为空时，成功提交显示模式变更通知的次数 |
| `NRedHDMIWakeRestored` | 干预后观察到音频引擎已关联的次数，出声情况仍需播放验证 |
| `NRedHDMIWakeTimeouts` | 检查达到上限仍未观察到引擎关联的次数 |
| `NRedHDMIWakeReplayFailed` | 出现且为 1 表示原生通知入口曾返回错误 |

## FairPlay 客户端兼容

FairPlay 兼容随 `-NRedVideoFix` 默认启用，在 macOS 14/15/26 / Darwin 23/24/25 的
受支持 VCN 2.2 APU 上生效。所有持有 `com.apple.private.fpsd.client=true`
权限的进程统一应用 AMD 驱动侧解码子集及内容保护工厂 PSP 适配，不再按 Music／TV 等进程名区分；
AppleGVA 与编码代码保持原样。三系统均选择 18 项 AMD 解码补丁，通过完整函数和引用动态核验。
`NRedDRMVideoRevision=5` 标识此统一路径，不代表 DRM 视频已修复。
补丁安装状态不代表受保护视频可播放。范围、诊断和验证步骤见
[FairPlay PSP 兼容说明](fairplay-psp-compatibility.md)。
