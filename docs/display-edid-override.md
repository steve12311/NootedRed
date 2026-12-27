# 高刷 10-bit 合成负载分析与按端口 DeviceProperties EDID 覆盖（DisplayEDID）

- **日期**：2026-12-27
- **硬件平台**：Lenovo Yoga 14s ACH 2021（AMD Ryzen 7 5800H / Cezanne，PCI ID `1002:1638`，32 GB DDR4-3200）
  - 内屏：CSOT `MNE007ZA1-1`（`2880×1800 @ 90 Hz` eDP，`DisplayVendorID 0x0e6f` / `DisplayProductID 0x1402`）
  - 外屏：KOIOS `K2719U`（`3840×2160 @ 60 Hz` DP，原生 10-bit）
- **系统环境**：macOS 26.7.5 Tahoe（Build `25G450`，Darwin 25）
- **涉及模块**：`NootedRed/DisplayEDID.hpp`、`NootedRed/DisplayEDID.cpp`、`NootedRed/X6000FB.cpp`、`tools/test_edid_override.py`

---

## 1. 背景现象与核心结论

### 1.1 问题现象
在 `2880×1800 @ 90 Hz`（HiDPI `1440×900`）内屏日常使用——尤其是打开远程桌面客户端（如 UU 远程 / OpenUU，60 fps 硬件解码窗口与桌面应用重叠显示）并拖动窗口或移动鼠标时，系统整体交互出现明显的“肉肉的”粘滞感与掉帧感：
- `GPU Activity(%)` 长期维持在 **`81% ~ 99%`**；
- `WindowServer` 单进程 CPU 占用高达 **`56.9% ~ 81.5%`**；
- `IOAccelerator` 中 `3d Busy` 占满约 **`65.5%`**，`clientGLWaitTime` 明显抬升；
- 同样硬件在 Windows 下运行相同远程桌面客户端完全流畅跟手。

### 1.2 核心根因
1. **并非 VCN 硬解故障或纹理创建瓶颈**：实测 VCN 硬件解码本身负载极低，客户端高频 `IOSurface` 纹理绑定总耗时不足 `1%` CPU / `0%` GPU 3D；真正吃满 GPU 的是 **`WindowServer` 的桌面合成管线**。
2. **伪 10-bit EDID 触发 64 bpp 浮点深色深合成**：内屏 `CSOT MNE007ZA1-1` 物理面板实际为 8-bit（抖动声明 10-bit），其出厂 EDID 第 20 字节写有 `0xB5`（`10 bpc`）。macOS 读取该字节后默认将内屏置于 **`30-Bit Color (ARGB2101010)`** 模式，迫使 `WindowServer` 在 `2880×1800 @ 90 Hz` 下启用 `RGBA16Float`（64 bpp）半精度浮点中间合成缓冲，叠加 macOS 26 Tahoe 多层窗口实时阴影与毛玻璃背景采样，直接打满核显共享 DDR4 内存带宽与 ROP 填充率。
3. **常规 EDID 注入手段在 macOS Tahoe + NootedRed 下均不生效**：
   - `/Library/Displays/Contents/Resources/Overrides/...` 用户态 `IODisplayEDID` 覆写已无法回灌到 `AMDRadeonX6000Framebuffer` 内核 DAL；
   - `AAPL00,override-no-connect` 是 `WhateverGreen` 定义的内核拦截约定键而非 Apple 原生驱动属性，原版 `NootedRed` 未消费该属性，直接写入 OpenCore `config.plist` 不会生效；
   - 若在 `NootedRed` 内硬编码把 `0xB5` 改为 `0xA5`，既违背面板原始硬件描述，也会误伤原生支持 10-bit 的外接 4K 显示器。

### 1.3 最终方案与实测收益
参考 `WhateverGreen` 的通用按端口 `DeviceProperties` 注入契约，在 `NootedRed` 的 `AMDRadeonX6000Framebuffer` DAL 读取源头 `dal_ddc_service_read_edid` 实现了通用的 **`DisplayEDID` 按端口 EDID 覆盖模块**（支持 `AAPL00..05,override-no-connect` 与 `@0..5,override-no-connect`）。仅在 `config.plist` 中为内屏端口 `0` 注入 `8-bit (0xA5)` 修正版 EDID、外接端口保持原样不拦截后：
- 内屏开机原生工作在 **`24-Bit Color (ARGB8888)`**（`NRedKernelFlipFormat0 = 4`），外接 4K 显示器独立保留原生 **`30-Bit Color`**；
- 同场景下 `GPU Activity` 从 **`81%~99%` 直降至 `49%`**，`WindowServer` CPU 从 **`56.9%~81.5%` 降至 `35.5%~37.6%`（-53%）**，SDMA 带宽减半，鼠标与窗口拖动恢复干脆跟手。

---

## 2. 完整排查过程（逐项剖析与排除）

### 2.1 第一步：核显频率下限（GFXCLK）与唤醒响应排查
起初观察到轻负载下 Cezanne 核显 `GFXCLK` 常驻 `400 MHz`，突发拖动窗口时存在升频滞后。通过在 `SMCAMDProcessor`（SMU v12.0 MP1 邮箱 `CMD=0x03B10A08`，`PPSMC_MSG_SetHardMinGfxClk = 0x31`）与 `YogaControl` 中加入三档最低频率联动（省电 `400 MHz` / 均衡 `800 MHz` / 性能 `1200 MHz`）以及 `2000 MHz` 锁频对比测试：
- 提高 `GFXCLK` 下限消除了静态桌面突发交互的升频微顿挫；
- **但在打开远程桌面（UU 远程 / OpenUU）重叠窗口时，即便锁频运行，系统鼠标与窗口拖动依旧存在明显粘滞感**，说明渲染管线每帧的真实工作量超出了 90 Hz（`11.1 ms`）帧预算。

### 2.2 第二步：排除 VCN 2.0 硬件解码与 DPG 电源门控嫌疑
针对“Windows 下不卡、macOS 下开远程解码就肉”的现象，对 `IOAccelerator` 硬件计数器进行了实时采样：
- 远程桌面 60 fps 解码期间，VCN 硬件解码单元占用率极低，瓶颈完全集中在 **`3d Busy`（高达 `1,870 ~ 1,964 ms / 3s`，即 `65.5%`）** 与 `DMA Busy`；
- **避坑记录**：排查期间曾验证关闭 VCN 动态电源门控（`EnableVCNDPG = 0`），实测在 Cezanne VCN 2.0.2 上会导致启动黑屏（固件强依赖 DPG 模式初始化），因此**严禁在 Cezanne 上设置 `EnableVCNDPG = 0`**。

### 2.3 第三步：排除每秒 ~422 次 `IOSurface` 纹理创建的嫌疑
深度采样发现远程桌面渲染期间系统每秒发生约 `422` 次 `IOSurface` Metal 纹理对象创建。为确认这是不是导致卡顿的驱动开销：
1. 反汇编了客户端 `libstreamer.dylib`、`QuartzCore`（`CA::OGL::MetalContext::update_surface`）以及 `AMDRadeonX5000MTLDriver`（`initIOSurfaceWithDevice:` 与 `isIOSurfaceSharedMetalTexture`）；
2. 在 Cezanne 实机编写微基准对 `MTLDevice.makeTexture(descriptor:iosurface:plane:)` 执行 1,000 次真实调用测速：
   - 干净缓存耗时：**`11.1 µs / 次`**
   - 脏缓存耗时：**`23.6 µs / 次`**
   - 折算每秒 422 次调用总开销仅 **`4.7 ~ 9.9 ms/s`（`< 1%` CPU，`0%` GPU 3D）**，并非性能瓶颈。
3. 进一步按进程统计 `IOAccelerator` 的 `accumulatedGPUTime`，证实 **GPU 3D 负载几乎 100% 来自 `WindowServer`**，而非远程桌面进程本身。

### 2.4 第四步：锁定真凶——`30-Bit Color (ARGB2101010)` 90 Hz 合成带宽翻倍
检查 `WindowServer` 显示模式表（`CGSGetCurrentDisplayMode` / `system_profiler SPDisplaysDataType`）与 `NRedKernelFlipFormat0` 发现：
- 内屏 `CSOT MNE007ZA1-1` 的 EDID 第 20 字节为 **`0xB5`**（Digital Input, `10 bpc`）；
- macOS 默认为内屏选用了 `mode 1`（`1440×900` HiDPI @ `90 Hz`，物理 `2880×1800`，`depth = 8`，`bps = 10`，**`Framebuffer Depth: 30-Bit Color (ARGB2101010)`**）；
- 在 `30-Bit Color` 模式下，当屏幕上存在持续 60 fps 刷新的远程桌面视频层且与其他应用窗口重叠时，`WindowServer` 会以 **`RGBA16Float`（64 bits/pixel）** 格式对多层离屏缓冲做混合与滤波，叠加 macOS 26 Tahoe 的高频多通道窗口特效（采样栈热点集中在 `ShadowNode::apply` 动态内容感知阴影模糊、`GlassBackgroundFilter::render` + `capture_backdrop` 背景毛玻璃捕获、`MaskCorners::begin` 圆角拷贝），每帧读写带宽较 8-bit `ARGB8888`（32 bits/pixel）直接翻倍。

在同一桌面布局（`UU远程 1197×814` 实时解码 + `Antigravity` 窗口重叠，90 Hz HiDPI `1440×900`）下，通过 `CGSConfigureDisplayMode` 在线将内屏从 `mode 1`（10-bit）切至 `mode 0`（8-bit）进行严格 A/B 实测：

| 指标（`2880×1800 @ 90 Hz`，相同重叠窗口负载） | `mode 1`：`30-Bit Color (ARGB2101010)` | `mode 0`：`24-Bit Color (ARGB8888)` | 变化幅度 |
| :--- | :--- | :--- | :--- |
| **`GPU Activity (%)`** | `81% ~ 99%` | **`49%`** | **大幅回落，脱离满载饱和** |
| **`WindowServer` CPU 占用** | `56.9% ~ 81.5%` | **`35.5% ~ 37.6%`** | **下降约 53%** |
| **`3d Busy`（每 3 秒窗口）** | `1,870 ~ 1,964 ms`（`65.5%`） | **`1,274 ~ 1,286 ms`（`42.5%`）** | **下降约 34%** |
| **`DMA Busy / SDMA0`（每 3 秒窗口）** | `132 ms` | **`64 ~ 69 ms`** | **下降约 50%** |
| **主观鼠标与窗口拖动体感** | 明显粘滞、“肉肉的” | **干脆跟手** | 帧时间回到 11.1 ms 预算内 |

> 注：切换为 8-bit 后剩余的约 `37% ~ 42%` 3D 占用来自 macOS 26 Tahoe `WindowServer` 对 90 Hz 重叠窗口执行的 `ShadowNode` / `GlassBackgroundFilter` / `MaskCorners` 原生视觉特效合成，属于系统正常负载，不再造成掉帧或粘滞。

---

## 3. 为什么常规 EDID 修改方式均不奏效

确认将内屏修正为 `8-bit` 可彻底解决粘滞感后，我们验证了常规黑苹果 EDID 注入路径并定位了各自失效的原因：

### 3.1 用户态 `/Library/Displays/Contents/Resources/Overrides` 覆写失效
早期 macOS 常用在 `/Library/Displays/Contents/Resources/Overrides/DisplayVendorID-e6f/DisplayProductID-1402` 中写入 `IODisplayEDID` 的方式覆盖显示器描述。实测在 macOS 26 Tahoe + `AMDRadeonX6000Framebuffer` 上：
- 内核 AMD 显示驱动在开机早期直接通过 DAL（Display Abstraction Layer）`dm_helpers_read_local_edid` → `dal_ddc_service_read_edid` 从 eDP AUX 通道读取面板物理 EDID，并立即执行 `dm_helpers_parse_edid_caps` 锁定链路最大色深（`10 bpc`）；
- macOS Tahoe 不再将用户态 `Overrides` 目录中的 `IODisplayEDID` 回推至内核 `AGDC::setFbEdid`。重启后 `ioreg` 中的 `IODisplayEDID` 依旧是面板原始的 `0xB5`，系统仍运行在 `30-Bit Color`。

### 3.2 直接在 OpenCore `config.plist` 注入 `AAPL00,override-no-connect` 无效
在 Intel / AMD 独显黑苹果中，标准做法是在 `config.plist -> DeviceProperties` 下注入 `AAPL00,override-no-connect`。然而：
- `AAPL00,override-no-connect` **并不是 Apple 原生 `AMDRadeonX6000Framebuffer` 识别的属性**，而是 `WhateverGreen` 定义并由其在内核态挂钩帧缓冲驱动来实现注入的约定属性；
- AMD APU 核显使用的 `NootedRed` 与 `WhateverGreen` 互斥，而此前 `NootedRed` 并未实现该属性的读取与 DAL EDID 拦截，因此写入 `config.plist` 的数据只停留在 `IGPU` 的 IORegistry 属性表里，不会被显示驱动读取。

### 3.3 为何采用 `config.plist` 按端口配置而非驱动硬编码降级
虽然可以直接在内核驱动里硬编码将所有 `0xB5` 改成 `0xA5`，但这种做法并不可取：
1. Yoga 14s 这块内屏出厂固件本身就是按 `10 bpc` 编写的规范 EDID，驱动不应在用户未要求时私自篡改硬件能力报告；
2. 当外接原生支持 10-bit 的 4K 显示器（如 `KOIOS K2719U`）时，外屏应当保留原生 10-bit 输出，只有需要减负的内屏端口才降为 8-bit。

因此最合理的通用架构是：**对齐 `WhateverGreen` 生态成熟的 `DeviceProperties` 按端口属性契约（`AAPL00..05,override-no-connect` / `@0..5,override-no-connect`），由 `NootedRed` 在内核 DAL 源头读取并按端口精准拦截。**

---

## 4. `DisplayEDID` 内核拦截设计与实现

### 4.1 拦截点选择：`dal_ddc_service_read_edid`
对 macOS `AMDRadeonX6000Framebuffer` 二进制逆向分析可知，DAL 读取任意物理显示端口本地 EDID 的调用链为：

```text
dc_link_detect / dm_helpers_read_local_edid
  └─> dal_ddc_service_read_edid(ddc_service*)
        ├─ 清空并填充 ddc_service 内部 EDID 缓冲区 (ddc + ddcBuffer, 容量 2048 字节)
        └─ 写入实际读取长度 (ddc + ddcLength) 并返回字节数
  ├─> dm_helpers_parse_edid_caps(...)   // DAL 解析色深 bpc、色域、时序、音频能力
  └─> IOKit getDDCBlock(...)            // 向 IODisplayConnect / WindowServer 发布 IODisplayEDID
```

直接挂钩 `dal_ddc_service_read_edid` 具有两个显著优势：
1. **单点根源统一**：一次替换 `ddc_service` 内部缓冲区与长度后，后续 DAL 内部 `dm_helpers_parse_edid_caps` 与 IOKit 暴露给用户态 `WindowServer` 的 `IODisplayEDID` 全部自动生效，无需多处打补丁；
2. **天然关联物理端口**：通过 `AmdDalHelper -> dal -> dc (displayCore) -> links[0..n-1]` 中每个 `dc_link` 持有的 `ddc_service*` 指针，可以精确反查当前正在读取的是第几个物理端口（`port 0..5`）。

### 4.2 动态指令核验（零硬编码私有偏移）
为保证在 macOS 14 / 15 / 26（Darwin 23 / 24 / 25）不同版本 `AMDRadeonX6000Framebuffer` 上均安全可靠，`NootedRed/DisplayEDID.hpp` 不硬编码任何 C++ 私有结构体偏移，而是在加载时从驱动机器码动态提取并执行双向交叉验证：

| 解析字段 | 提取来源与双向交叉核验条件 |
| :--- | :--- |
| `Layout::dal` | 同时匹配 `AmdDalHelper::getDal` 与 `AmdDalHelper::free`，要求两处访问偏移一致、指针自然对齐且 `< 0x100` |
| `Layout::pci` | 同时匹配 `AmdDalHelper::dalGetRegistryProperty` 与 `AmdDalHelper::initWithController`，双向偏移一致且 `!= dal`；用于 `NRed::ownsIGPU(pci)` 确认核显归属，绝不误改系统中并存的 AMD 独显 |
| `coreOffset` / `links` / `linkCount` | 从链路遍历函数指令流提取，核验前后两次解引用偏移完全一致且在合法区间内 |
| `linkDdc` / `readEdid` | 从 `sink` EDID 读取调用点提取 `link -> ddc_service` 偏移与相对 `call` 目标地址，并校验 `sink` 临时缓冲容量恰好等于 `2048` |
| `ddcLength` / `ddcBuffer` / `ddcCapacity` | 同时从调用方拷贝指令与被调函数 `dal_ddc_service_read_edid` 内部清零/写长度指令提取，要求调用方与被调方偏移 100% 一致、`ddcBuffer == ddcLength + 4` 且 `ddcCapacity == 2048` |

任何一项核验失败时，`DisplayEDID::install` 立即放弃安装并记录 `NRedEDIDOverrideState = 2`，不影响原生驱动正常启动。

### 4.3 属性读取、EDID 完整性校验与热插拔边界
- **支持键名**（挂载在核显 `IGPU` PCI 设备节点下，端口 `X` 取 `0..5`）：
  - 主键名：`AAPL00,override-no-connect` ～ `AAPL05,override-no-connect`
  - 兼容别名：`@0,override-no-connect` ～ `@5,override-no-connect`
- **无配置零开销**：若 `IGPU` 节点上未配置任何上述属性，`DisplayEDID::install` 直接返回，**不安装任何内核钩子**。
- **严格 EDID 校验（`DisplayEDID::validEDID`）**：
  1. 数据类型必须为 `OSData`，字节长度位于 `[128, 2048]` 且为 `128` 的整数倍；
  2. 前 8 字节必须匹配标准 EDID 头 `00 FF FF FF FF FF FF 00`；
  3. 基础块第 126 字节声明的扩展块数量满足 `bytes[126] + 1 == length / 128`；
  4. **每一个 128 字节分块**的字节累加和必须满足 `(sum & 0xFF) == 0`。
  - 校验未通过的端口会被拒绝并在 `NRedEDIDOverrideRejected` 位掩码中置位。
- **外接端口防幽灵显示器保护**：
  - 端口 `0`（笔记本 eDP 内屏）：允许在 `nativeLen == 0` 时回退注入（兼容面板物理 DDC/AUX 读取失败的救砖场景，与 `override-no-connect` 原始语义一致）；
  - 端口 `1..5`（HDMI / DP 外接端口）：仅当 `nativeLen > 0`（物理显示器确实已连接）时才替换 EDID；未插线时保持返回 `0`，避免系统出现未插线的幽灵外接显示器。
- **启动参数开关**：传入 `-NRedNoEDIDOverride` 可临时禁用全部 EDID 覆盖以做 A/B 对照。

---

## 5. OpenCore `config.plist` 配置指南

### 5.1 确认核显真实的 `PciRoot` 路径
在很多 AMD 笔记本（包括 Lenovo Yoga 14s ACH 2021）的 ACPI DSDT 中，`PCI0` 的 `_UID` 为 **`1`** 而非 `0`，因此 OpenCore `DeviceProperties -> Add` 中核显的正确路径是：

```text
PciRoot(0x1)/Pci(0x8,0x1)/Pci(0x0,0x0)
```

> 提示：若误写为 `PciRoot(0x0)/Pci(0x8,0x1)/Pci(0x0,0x0)`，OpenCore 不会把属性注入到 `IGPU@0` 节点。重启后可通过 `ioreg -lw0 -r -n IGPU | grep override-no-connect` 验证属性是否已落到核显节点上。

### 5.2 将面板 EDID 从 10-bit 改为 8-bit 的计算方法
1. 从 `ioreg -lw0 | grep IODisplayEDID` 导出内屏原始 128 字节 EDID；
2. 定位第 **20 字节**（0-based 偏移 `20`，即 `Video Input Definition`）：
   - 数字接口（Bit 7 = `1`）下，`Bits [6:4]` 定义单通道色深（Color Bit Depth）：
     - `011`（例如 `0xB5`）= **10 bpc**
     - `010`（例如 `0xA5`）= **8 bpc**
   - 将 `0xB5` 改为 `0xA5`（数值减少了 `0x10`）；
3. 更新第 **127 字节**（0-based 偏移 `127`，基础块校验和）：
   - 为维持 128 字节累加和模 256 为 `0`，将第 127 字节加上 `0x10`（例如 Yoga 14s 内屏从 `0xD3` 改为 `0xE3`）。

### 5.3 `config.plist` 示例（仅覆盖端口 0 内屏，外屏保留原生色深）

```xml
<key>DeviceProperties</key>
<dict>
    <key>Add</key>
    <dict>
        <key>PciRoot(0x1)/Pci(0x8,0x1)/Pci(0x0,0x0)</key>
        <dict>
            <key>AAPL00,override-no-connect</key>
            <data>
            AP///////wAObwIUAAAAAAAeAQSlHhN4Au6Vo1RMmSYPUFQAAAABAQEBAQEB
            AQEBAQEBAQEBtshAoLAITnAwIDYALrwQAAAYAAAAAAAAAAAAAAAAAAAAAAAY
            AAAA/gBDU09UIFQzCiAgICAgAAAA/gBNTkUwMDdaQTEtMQogAOM=
            </data>
        </dict>
    </dict>
</dict>
```

---

## 6. 诊断属性与验证方法

### 6.1 IORegistry 诊断属性（位于 `IGPU` 节点）

| 属性名 | 类型 | 含义 |
| :--- | :--- | :--- |
| `NRedEDIDOverrideConfigured` | `UInt32` 位掩码 | 已通过 EDID 校验并加载配置的端口位掩码（如 `bit 0 = 1` 表示端口 0 已配置） |
| `NRedEDIDOverrideRejected` | `UInt32` 位掩码 | 配置了属性但未通过长度、魔数头或校验和检查的端口位掩码（无错误时不发布） |
| `NRedEDIDOverrideState` | `UInt32` | `1` = 钩子已安装并启用；`2` = 驱动指令核验或锁分配失败；`3` = `routeMultiple` 安装失败 |
| `NRedEDIDOverrideApplied` | `UInt32` 位掩码 | 已在实际 `dal_ddc_service_read_edid` 调用中完成 EDID 替换的端口位掩码 |

### 6.2 离线回归测试
仓库提供了 `tools/test_edid_override.py`（开启 ASan + UBSan），同时使用合成 Mach-O 桩与本机 / KDK 真实 `AMDRadeonX6000Framebuffer` 二进制核验指令解析、校验和过滤、端口 0 无连接回退、外接端口未插线保护及多设备归属隔离：

```sh
python3 tools/test_edid_override.py --native /
```

### 6.3 实机启动验收
在 Yoga 14s ACH 2021（macOS 26.7.5 `25G450`）清理 `/Library/Displays/Contents/Resources/Overrides` 旧残留并重启后核验：

```sh
ioreg -lw0 | grep -E '"NRedEDID|"NRedKernelFlipFormat|"IODisplayEDID"'
system_profiler SPDisplaysDataType | grep -E 'Resolution:|UI Looks like:|Framebuffer Depth:'
```

实机验收结果：
- `NRedEDIDOverrideConfigured = 1`、`NRedEDIDOverrideState = 1`、`NRedEDIDOverrideApplied = 1`；
- `IODisplayEDID` 第 20 字节与末尾校验和直接由内核输出为 `0xA5` / `0xE3`；
- `NRedKernelFlipFormat0 = 4`，`system_profiler` 报告 `2880 x 1800`（`1440 x 900 @ 90.00Hz`），**`Framebuffer Depth: 24-Bit Color (ARGB8888)`**；
- 外接端口未配置 `AAPL01,override-no-connect`，接入原生 10-bit 4K 显示器时不受影响，独立保持 `30-Bit Color`。
