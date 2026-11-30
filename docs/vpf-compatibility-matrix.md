# VPF 兼容与拒绝矩阵

> 本表记录当前代码的准入边界。合成缓存和用户态测试不等于实机硬件验收。

## 1. 系统与启动入口

| 系统 | Darwin | 显示入口 | 视频入口 | VPF 状态 |
| --- | --- | --- | --- | --- |
| macOS 14 Sonoma | 23 | `-NRedDisplayFix`；RB+、Metal 与 OpenGL 拓扑 | `-NRedVideoFix`；`UserSonomaVideoData` 动态解析 | Manifest 覆盖 |
| macOS 15 Sequoia | 24 | `-NRedDisplayFix`；RB+、Metal 与 OpenGL 拓扑 | `-NRedVideoFix`；`UserSequoiaVideoData` 动态解析 | Manifest 覆盖 |
| macOS 26 Tahoe | 25 | `-NRedDisplayFix`；RB+、Metal 与 OpenGL 拓扑 | `-NRedVideoFix`；`UserVideoDecodeData` 动态解析 | Manifest 覆盖 |

没有新增 VPF boot-args；`NRedECFix` 等与 VPF 无关。

## 2. 显示组

支持的 PCI ID（`UserSurfaceSyncData::DevicePatches`）：

`0x1638`、`0x15D8`、`0x15DD`、`0x15E7`、`0x1636`、`0x164C`。

| 功能 | Darwin 23 | Darwin 24 | Darwin 25 | 证据 |
| --- | --- | --- | --- | --- |
| Metal 拓扑 | 动态定位 | 动态定位 | 动态定位 | 核对完整函数和常量，重建当前相对位移 |
| OpenGL 拓扑 | 页内核验 | 页内核验 | 页内核验 | 核对完整代码块和引用 |

`UserPatchCoordinator` 在显示与视频模块均成功安装时调用原生入口一次，再以 `vm_map`
为租约键执行显示和视频回调；映射函数不可用时退回 task 身份，映射结果为空时跳过。
OpenGL 使用已验证页内的完整块匹配，参考页证据用于交叉核验而非固定写入偏移。
内核证据和离线语义报告不改变运行时准入。

三个系统启用相同显示组。SRD 按 Darwin 版本选择参考数据。
已知部分 Darwin 25 构建与参考 OpenGL 数据不匹配时会拒绝安装。

关键拒绝/诊断键：

- `NRedImmediateSyncRejected`：参数/MapGate/符号/路由失败。
- `NRedImmediateSyncDynamicRejected`：动态显示计划核验失败。
- `NRedPatchCoordinatorEnabled/Skipped/Rejected/Peak`：两个模块协调、单模块回退、Hook 安装失败或
  活动 map lease 峰值。
- `NRedDisplayVPFPlanState/Sites/Verified`：本进程 Metal 计划读回状态，仅诊断用。
- `NRedOpenGLVPFRevision/PlanVerified/ManifestMask/EvidenceMask`：OpenGL 页计划与参考证据
  交叉核验状态；不代表 GPU 已执行。
- `NRedKernelDisplayEvidenceRevision`、`NRedKernelGFX9*`、`NRedKernelKext*`、
  `NRedKernelFramebuffer*`、`NRedKernelScanout*`、`NRedKernelFlip*`：只读证据；
  不表示 HDR/Flip/GFXOFF 已修复。

## 3. 视频组

支持的 VCN2.2 PCI ID（`VCNCapabilities`）：`0x15E7`、`0x1636`、`0x1638`、`0x164C`。
Manifest 覆盖和合成测试不能证明各设备已通过实机验收。

| 功能 | Darwin 23 | Darwin 24 | Darwin 25 |
| --- | --- | --- | --- |
| 用户态视频补丁 | `UserSonomaVideoData` 动态；所有 UUID | `UserSequoiaVideoData` 动态；所有 UUID | `UserVideoDecodeData` 动态；所有 UUID |
| FairPlay | entitlement `com.apple.private.fpsd.client`；18 项 AMD 解码子集 | entitlement `com.apple.private.fpsd.client`；只选 AMD 解码子集 | 同左 |
| AppleGVA / 编码 | 普通进程应用；FairPlay 保持原生 | 原生策略；编码补丁不在 FairPlay 子集 | 同左 |
| 受保护视频黑屏 / 固件证书 | 未解决 | 未解决 | 未解决 |

关键拒绝/诊断键：

- `NRedVCNUserRejected`：能力/符号/路由/MapGate 初始化拒绝。
- `NRedVCNUserDynamicRejected`：动态视频计划核验失败。
- `NRedVCNUserMixed` / `NRedImmediateSyncD08`：混合状态拒绝。

## 4. Manifest 覆盖

| FeatureId | Darwin | 设备 | 站点 | 说明 |
| --- | --- | ---: | ---: | --- |
| `Vcn2Decode` | 23 / 24 / 25 | 4 | 23/实例 | 视频补丁表；含编码相关站点，但 FairPlay 仍按位掩码选解码子集 |
| `DisplaySRD` | 23 / 24 | 6 | 2/实例 | 版本专属动态完整函数 |
| `DisplaySRD` | 25 | 0 | 2 | 静态 `SrdSharedPatches`；`ExactValidatedBuild` |
| `DisplayOpenGLHwInfo` | 23 / 24 / 25 | 6 | 1/实例 | DVPF：完整页块，页内 281 B |
| `KernelGFX9Capabilities` / `KernelDCNScanout` / `KernelFramebuffer` | 23 / 24 / 25 | 0（共用） | 0 | 仅符号/ABI 描述，不进入用户态事务 |
| `Vcn2Encode` | — | — | — | 未拆独立 Manifest；编码站点在视频表中 |
| `AppleGVASelection` / `FairPlayNativeDecodeSubset` | — | — | — | 由现有 FairPlay 策略与掩码控制 |

DVPF 的 `DisplayManifestData.hpp` 由 `tools/dvpf/generate_display_manifest.py` 生成；
上表 DVPF 行只描述只读清单，不改变运行时准入。

## 5. 证据边界

- 合成缓存通过不代表实机通过；当前最终生命周期 Hook 尚未完成实机验证。
- Manifest 中存在站点不代表功能在所有设备或系统中已启用；运行时仍受 boot-args、PCI、
  entitlement、守卫及 UUID/字节核验约束。
- 视频补丁表不代表其他视频格式或受保护视频已经支持。
- Video 生产路径使用 Manifest、Planner、VerifiedPatchPlan 和共享缓存事务执行器；
  Display 的 Resolver 和准入仍沿用现有入口。
- 离线语义分析与补丁站点审计不放宽运行时准入或拒绝条件。
