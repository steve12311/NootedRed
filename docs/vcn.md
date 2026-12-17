# Vega 核显 VCN 解码接入

## 范围

实验性接入按 `VCNCapabilities.hpp` 的能力表选择设备，内核与用户态共用这一判定。
当前开放 PCI `1002:15E7 / 1636 / 1638 / 164C` 的 VCN 2.2 路径；
`1002:15D8 / 15DD` 保留分类但不接入 VCN1。能力表必须与 NRed 原有设备分类一致，
生成器发现重复、遗漏或未经核实的 VA 分类时拒绝生成。

| PCI ID | NRed 家族 | 视频代际 | 本次接入 |
| --- | --- | --- | --- |
| `15D8 / 15DD` | Picasso / Raven（含 Raven2） | VCN 1.x | 拒绝，尚未实现 VCN1 桥接 |
| `1636 / 164C` | Renoir 系列 | VCN 2.2 | 显式启用的实验路径，待实机验收 |
| `1638 / 15E7` | Cezanne / Barcelo 系列 | VCN 2.2 | 保留 Cezanne 路径，新增设备待实机验收 |

代际依据 [Linux 内核 AMD 硬件组件表](https://www.kernel.org/doc/html/v6.17/gpu/amdgpu/amd-hardware-list-info.html)。
同一视频代际是复用现有桥接的依据，不代表 Apple 驱动已经支持或新设备已经硬解成功。

用户态适配在 Darwin `23/24/25` 统一按版本专属完整函数和实际引用核验后安装，
23 不再走缺少数据的拒绝分支。原第一阶段的编解码格式与尺寸拦截器已整体移除；
历史记录见 [VCN2 第一阶段](vcn2-phase1.md)。
14/15 的既有配置与限制见
[多系统适配](macos-multi-os-compat.md)。VCN 启用前还必须通过已核实的内核 ABI：两侧硬件虚表的六个槽位
分别核对具名方法身份或完整 getter 内容，包含 getter 访问的字段偏移；不兼容时不安装桥接。
引擎写入复用 X5000 的 PM4 引擎数组基址与 `kAMDHWEngineTypeVCN0`，不另设 `0x3F8` 常量。
这些检查验证当前桥接依赖的槽位与 getter，不能自动迁移任意新驱动布局。

三个系统的用户态补丁均进入动态解析，参考 UUID 也不跳过核验，
按映像路径、完整函数和实际相对引用生成补丁计划。具体约束见 [动态缓存匹配](user-cache-dynamic.md)。
使用 `-NRedVideoFix` 显式启用；显示修复另用 `-NRedDisplayFix`。
完整组合见 [启动参数](boot-arguments.md)。
默认关闭，未增加独显或其他视频代际的支持。

## 实现

X5000 加速器启动前请求可选加载 X6000；只有同步加载、两侧 hook 准备成功才接入
原生 VCN2 引擎、视频上下文与客户端。加载失败／延迟时不在既有实例中途启用。
启动 hook 还核对真实 PCI vendor 和设备 ID 必须与 NRed 检测的核显一致；
另一设备即使在能力表中，也不能触发本机接入。
插件库依赖保持不变，跨驱动虚调用按本机虚表修正，包含 GFXOFF 等待配对。

四种 VCN2 设备复用当前 X5000/X6000 的引擎槽位、VCN 通道、GFX9 SML 与 AddrLib 路径。
VA identify 载荷分别按本机 PCI 生成，只将该设备映射到已有的视频分类 5；
该分类用于选择 VCN2 解码能力，不把核显的 GFX/AddrLib 家族改成 Navi。
其他 PCI 分类、IOKit 错误出口和错误 type 请求保留原生行为。
视频工厂、RV AddrCreate、swizzle 修正与 AppleGVA 选择沿用既有实现。

用户态补丁仅写入布局与代码核验通过、具有 RX 保护的进程私有 COW 页；支持重排后跨页的补丁。
失败时回滚已写字节并恢复保护；保留原生返回值。生成头文件不手工修改。
AppleGVA 在无 Intel、仅 AMD 可用的机型回退出口选择已有的 AMD 解码器，
保留混合 GPU、已知机型、显式设备请求及无可用 GPU 的原生选择。

### MMHUB 同步与 VCN2 恢复

实现参考 [HiMetre 的 MMHUB 与 VCN2 故障分析](https://github.com/HiMetre/NootedRed/tree/66b604d67c56d7436af9b7b6dff01611c031398f)。

MMHUB、VCN 跨驱动调用和恢复钩子共用 `RadeonImage`。内核侧通过 `PatternSolveRequest` 解析驱动符号，
再用 Lilu 在有界代码窗口内匹配指令。跨驱动调用按方法核对接收者、调用次数和顺序，
生成表中的函数内偏移只用于离线比对。恢复钩子按方法地址在对应虚表中查找唯一槽位。
写入前在内核写锁内再次核验。匹配失败时跳过对应补丁组。

X5000 的 MMIO 和 SDMA 路径都在写入失效请求后回读本轮 REQ，再轮询 ACK。
SDMA 根据当前指令识别循环结构，核对回跳和退出目标后重新计算分支位移。
SDMA 初始化复用原生的回读指令，保留 GFXHUB 附加命令和 MMHUB 循环出口。
MMIO 和 SDMA 必须同时通过核验才会写入。该补丁可以脱离 VCN 单独启用。

恢复路径从原生方法提取队列、通道和提交参数的字段位置，并核对解码和编码两条路径。
引擎绑定时按实际类大小检查访问范围。跨驱动硬件槽位、VCN2 帧格式和命令编号仍按已验证的 ABI 限制，
不接受未知的调用约定。

正常启停始终由原生驱动处理，即使 MMHUB 回读关闭或核验失败也一样。
联合复位只读取 `stopQueue` 的指令来定位引用计数和启用标志，重启队列时直接调用核验过的原生 `initHardware`。

桥接引擎复位时，先按原生引用计数确定活跃队列。编码和低延迟编码共用计数。
只有全部停用且故障记录未变时，才请求 X5000 清除本次观测到的 MMHUB 故障。
停止失败时尝试恢复已停队列。停用、重新启动或时间戳中断恢复失败时，返回失败并清零重放掩码。
普通提交继续调用原方法。仅对 `SKIP_IB` 或空 IB，使用原生命令接口生成 NOP 和 Fence。
提交成功表示硬件接收了同步帧，跳过的作业没有产生视频结果。

## 生成与验证

在当前适配的 macOS 主机执行；不匹配的驱动／缓存不得直接复用补丁：

```sh
python3 tools/build_vcn_kernel_patch.py
python3 tools/build_video_decode_patch.py
python3 tools/test_vcn_candidate.py
python3 tools/test_vcn_addr_profile.py
python3 tools/test_video_cache_dynamic.py
python3 tools/test_video_cache_dynamic.py --sanitize
python3 tools/test_cache_resolver_reference.py
python3 tools/test_vcn_native_load.py
python3 tools/test_vcn_engine_bridge.py
python3 tools/test_vcn_kernel_abi.py
python3 tools/test_vcn_kernel_abi.py --sanitize
python3 tools/test_vcn_idle_calls.py
python3 tools/test_vcn_kernel_install.py --sanitize
python3 tools/test_vcn_engine_lifetime.py
python3 tools/test_vcn_recovery.py
python3 tools/test_vcn_recovery.py --native 25 /
python3 tools/test_vcn_gva_choice.py
python3 tools/test_compute_vtable.py
```

恢复测试默认运行 ASan/UBSan 队列和提交模拟。`--native <Darwin 主版本> <根目录>` 可重复，
根目录应含对应系统或已解包 KDK 的 `System/Library`。原生样本覆盖 23J631、24H241、25G342。
原生恢复测试还会移动代码块、分支目标和虚表槽位，检查重复匹配、错误跳转和写锁内变更。
`test_vcn_kernel_install.py --sanitize --native <Darwin 主版本> <X6000 可执行文件>` 可逐个比对原生调用点。
中间文件位于 `build/vcn/`，子进程限时 60 秒。
VA 回归对每份载荷穷举完整 16 位 PCI 空间，并验证 IOKit 失败和错误请求；
启动回归直接编译实际 capability gate，覆盖真实 provider 不符、加载延迟与失败。
引擎回归编译实际 X5000 槽位写入、分配失败、跨驱动 cast 尺寸检查和 SML/GFX access 路由；
COW 回归在四种设备上覆盖每个部分写入、保护失败、缓存与混合补丁拒绝及返回值保留。
版本回归使用作者的真实版本类，覆盖 Darwin 23/24/25 入口及范围外主版本拒绝；
ABI 回归编译实际核验函数，覆盖两侧所有槽位、getter 尾部变化、方法不符和地址边界，含 ASan/UBSan。
这些是 CPU 模拟，不能代替硬件初始化、视频码流与长期运行测试。
另执行 Debug、Research Release、Release 的构建与静态分析，
并以 `tools/test_vcn_package_dependencies.py <构建后的 Info.plist>` 检查加载依赖。

## 实机验收与限制

在 Cezanne `1002:1638`、macOS 26.7.3（25G342）上，先前的实测版本启用了 MMHUB 两条回读，
正常启停使用原生方法。H.264、HEVC 和 HEVC Main10 的 64×64 样本各解码 3 帧，
硬解与软件解码的像素摘要一致。三种格式的 1280×720 硬编均完成 24 帧并通过解码回读。

短时测试未触发联合复位或仅 Fence 重放。实际故障恢复、长时间并发和其他三种设备仍待验证。
Hackintool 检查曾触发 VCN0Dec 未完成与 WindowServer 看门狗，仍需单独复测。

验收覆盖 Hackintool 创建／销毁解码器、至少五分钟空闲后再启动、持续播放与桌面响应。
保留有次数上限的诊断字段／日志；记录触发时间、硬解属性及 `.gpuRestart`／WindowServer 报告。
`NRedVCNGVASelectionFix=1` 表示新选择补丁已随完整用户态事务写入并恢复 RX。
Apple TV 在线观看的密钥请求及系统网络／音频 panic 需要独立验收，renderer 选择修正
尚不能证明这些故障已解决。

## 并发编解码时的解码环

在使用 VCN2 桥接引擎的设备上，`VCNDecKeepAlive` 在编码仍有用户时延后复位最后一个解码会话的硬件环。再次打开解码会复用该环。最后一个编码会话关闭或系统进入休眠时补发原生释放。联合复位先停止活跃的编码环，再停止已延后释放的解码环，仅重启仍有用户的队列。

挂钩安装前核对引擎的 `initHardware`、`releaseHardware` 和 `setSuspendResumeState`。安装条件不满足时保留原有联合复位。`-NRedNoVCNResetFix` 同时关闭联合复位和解码环延后释放。

合入版已核对 Darwin 23（`23J631`）、24（`24H241`）和 25（`25G429`）的原生驱动样本。实际休眠唤醒和并发负载待用合入版验证。两份上游报告记录原 PR 的实现和实测结果。[并发解码停止分析](vcn2-concurrent-dec-stop-mmhub-fault-rca.md) · [时间戳桥接与重放审计](vcn2-wait-bridge-and-replay-audit.md)

## 诊断与回退

用 `ioreg -l -w0 -r -n IGPU | rg 'NRed(MMHub|VCN)'` 读取诊断。

| 属性 | 含义 |
| --- | --- |
| `NRedMMHubReadbackFix` | 3 表示 MMIO 和 SDMA 已一起安装 |
| `NRedVCNResetFix`、`NRedVCNFenceReplayFix` | 1 表示对应虚表已安装。三项安装状态均以 0 表示关闭，以 `0xFFFFFFFF` 表示拒绝安装 |
| `NRedVCNResetGroupReady` | 1 表示桥接引擎已绑定，引用计数字段在对象范围内 |
| `NRedVCNFenceReplayReady` | 1 表示引擎已绑定，解码、编码和低延迟编码通道的字段均在对象范围内 |
| `NRedVCNResets`、`NRedVCNResetGroupCount` | 复位尝试次数、成功恢复多条队列的次数 |
| `NRedVCNResetFailed`、`NRedVCNResetIrqFailed` | 恢复失败次数、其中时间戳中断恢复失败的次数 |
| `NRedVCNFaultCount`、`NRedVCNFaultCleared` | 复位时观测到的 MMHUB 故障次数、调用清除接口的次数 |
| `NRedVCNFenceReplayCount`、`NRedVCNFenceReplayFail` | 仅 Fence 提交的成功与失败次数 |
| `NRedVCNFenceReplayDec`、`NRedVCNFenceReplayEnc` | 解码队列的仅 Fence 提交成功次数、普通与低延迟编码队列的成功次数之和 |
| `NRedVCNReplayFlagVerified`、`NRedVCNGroupReplaySkipped` | 原生重放标志和分支校验状态。伴随缓冲区在其队列成功完成联合复位后的 5 秒内仅提交 Fence，成功时递增计数 |
| `NRedVCNWaitBridge`、`NRedVCNWaitBridgeCalls` | X6000 向 X5000 的时间戳桥接安装状态，转发计数最多发布到 64 |
| `NRedVCNSuspendLookup`、`NRedVCNQueueDrain` | 休眠通道查找与关闭会话时等候队列完成的安装状态 |
| `NRedVCNDecKeepAlive` | 1 表示解码环延后释放的三个挂钩均已安装 |
| `NRedVCNDecStopDeferred`、`NRedVCNDecStartReused` | 延后释放、复用解码环的次数 |
| `NRedVCNDecStopFlushed`、`NRedVCNDecStopFlushFailed` | 补发原生解码环释放的成功与失败次数 |

计数在首次发生相应事件时发布。实机对照应固定码流与并发负载，每次只切换[一项参数](boot-arguments.md)，
比较编解码并发、Metal 并发和睡眠唤醒后的故障计数增量、超时和输出内容。安装状态不能证明页错误已消失。

`NRedVCNRequested=1`、`CapabilityVersion=2`、`DeviceID` 和 `Generation` 表示能力判定已执行；
`Generation=0x0202` 表示 VCN 2.2，`0x0100` 只表示 VCN1 家族（不是精确的 IP 小版本）。
`NRedVCNRejected` / `UserRejected` 的 3/4/5 分别表示设备未知、系统未适配、视频代际未实现；
用户态的 1/2 仍表示符号缺失 / hook 失败。
`NRedVCNKernelABIRejected=1` 表示桥接依赖的虚表或 getter 不符；
`NRedVCNX5000ABIValidated` / `X6000ABIValidated` 表示对应驱动核验通过，不能代替真实硬解结果。

`NativeLoadReady`、`EngineAllocated`、`UserApplied` 和 `DecoderPID`
分别记录内核准备、引擎分配、用户态事务和解码进程。
`UserCacheUUID0..3` 记录实际缓存 UUID 的四个原始 32 位字；
`UserDynamicMatched` / `UserDynamicApplied` 分别表示动态解析成功／事务完成并恢复 RX，
`UserDynamicRejected` 表示内容或布局核验失败，`UserDynamicReads` 记录有上限的读取次数。
`UserD04=1` 表示缓存不匹配，`UserD06=1` 表示代码不匹配。
若同时看到匹配和拒绝记录，可对照 `UserCacheUUID0..3` 与 `UserRejectUUID0..3`。
例如，缺少视频映像的 DriverKit 缓存被拒绝时，系统缓存仍可正常应用补丁。
`UserEnabled` 只表示 hook 注册，不能作为硬解成功证据。

验收使用 `-NRedVideoFix`，记录 CPU/PCI、`sw_vers`、`uname -r`、诊断字段及解码器的
`UsingHardwareAcceleratedVideoDecoder` 属性，并对 H.264/HEVC 输出与软件解码做像素比较。
保留可启动的 EFI；发生异常时恢复旧 kext、移除 `-NRedVideoFix` 并重启。
