# GFX9 Metal 非 TCC 兼容 DCC 快速颜色清除与 `MTLLoadActionLoad` 局部重绘黑块根因分析与设计报告

本文记录 macOS Sonoma / Sequoia / Tahoe（Darwin 23–25）下 AMD Vega（GFX9）核显在 Metal 应用（如 OpenCode Desktop 2.7.0 等局部脏区重绘引擎）中出现 `8x8` 像素块量化黑条/黑块伪影（[`#31`](https://github.com/steve12311/NootedRed/issues/31) 症状 2）的排查过程、`AMDRadeonX5000MTLDriver` 二进制逆向分析、最小修复设计与实机验收数据。

- **日期**：2027-01-02
- **验证硬件平台**：Lenovo Yoga 14s ACH 2021（AMD Ryzen 7 5800H / Cezanne，PCI ID `1002:1638`，RID `0xC5`，`1 SE x 2 RB x 2 Pipes`，32 GiB DDR4，BIOS 固定 2 GiB 预留显存，双 HiDPI 30-bit 显示：内屏 `2880x1800 @ 90Hz` + 外接 Type-C DP `3840x2160 @ 60Hz`）
- **系统环境**：macOS Tahoe 26.7.3（Darwin 25.6.0，dyld 共享缓存 UUID `15EFBEC1-B70E-3550-8738-788A10099514`）
- **验证构建**：`org.ChefKiss.NootedRed` UUID `9E2A3DED-07E4-3967-BD46-E32EE71CB340`（`SHA-256: de03bdecebe5247d5369ee5ab86d563dafcc8b189802fb2d72217e048132bbac`）
- **覆盖范围**：Darwin 23 / 24 / 25（macOS Sonoma / Sequoia / Tahoe），Vega APU 白名单 `0x15D8`、`0x15DD`、`0x15E7`、`0x1636`、`0x1638`、`0x164C`
- **改动文件**：`tools/surface_sync_srd_shared_init.s`、`NootedRed/UserSurfaceSyncData.hpp`、`NootedRed/UserSequoiaSurfaceData.hpp`、`NootedRed/UserSonomaSurfaceData.hpp`、`tools/fixtures/sequoia-surface-15.8.1.json`、`tools/test_surface_sync_patch.py`、`tools/vpf/fixtures/baseline.json`、`tools/dvpf/fixtures/display-baseline.json`、`docs/dvpf-baseline.md`

---

## 1. 故障现象与核心结论

### 1.1 现象摘要
在开启 `-NRedDisplayFix`（无论是否同时开启 `-NRedUMA`）的 GFX9 核显上，运行采用**“首帧全屏离屏清屏 + 后续帧基于 `MTLLoadActionLoad` 与 Scissor 脏矩形局部重绘 + 着色器采样上屏”**渲染架构的 Metal 应用（典型代表为 OpenCode Desktop 2.7.0 / Rune 渲染器）时，UI 局部交互区域（如鼠标划过顶部标题栏按钮、标签页或悬停胶囊）会稳定出现黑色块状腐败：

- **严格的 `8x8` 像素网格量化**：在 32bpp（`MTLPixelFormatBGRA8Unorm`）下，每一个 `8x8` 像素块（恰好 `64 x 4 = 256 Bytes`，即 GFX9 单个 DCC 压缩块粒度）要么整块变为纯黑 `RGB(0, 0, 0)`，要么整块完全正常；不存在半块腐败或扫描线撕裂。
- **反直觉的“镂空反相”特征**：在脏矩形内部，**没有任何前景图元覆盖的纯背景 `8x8` 块全部变成纯黑 `(0, 0, 0)`**；凡是有图标、文字字形（Glyph Atlas alpha 混合）或异色悬停胶囊落入的 `8x8` 块，不仅前景像素完好，连该 `8x8` 块内的背景色（浅色主题 `#FAFAFA` 或深色主题 `#080808`）也 100% 正常保留。
- **与主题清屏色强绑定**：
  - 浅色主题（首帧清屏色 `#FAFAFA`，`RGB(250, 250, 250)`）：纯背景 `8x8` 块读回 `(0, 0, 0)`，产生醒目的黑条包边；
  - 深色主题（首帧清屏色 `#080808`，`RGB(8, 8, 8)`）：在 `270` 个脏区 `8x8` 块中，同样有 **`227` 个纯背景 `8x8` 块（`14,528` 像素）被篡改为 `(0, 0, 0)`**，仅 `43` 个含图标像素的 `8x8` 块保留正确的 `(8, 8, 8)` 背景（只是肉眼下 `#000000` 与 `#080808` 对比度低不易察觉）；
  - 若首帧清屏色改为纯黑 `(0, 0, 0, 1)` 或纯白 `(1, 1, 1, 1)`，黑块现象 **100% 消失**。

### 1.2 一句话根因结论
**在 `AMDRadeonX5000MTLDriver` 中，开启 TC 兼容 DCC（`dccInfo != NULL`）的私有渲染目标在 `CompressionMgr_Create` 时未置位 `mgr->flags` 的 `0x10` 标志位；当首帧通过 `MTLLoadActionClear` 以任意非 `0/1` 颜色 `C` 触发非 TCC 兼容 DCC 快速清屏（DCC 元数据码 `0x20`）并在采样前展开后，纹理状态缓冲仍残留 `CLEAR_WORD = C`，后续 `MTLLoadActionLoad` 渲染 Pass 因 `flags & 0x10 == 0` 仍无条件开启 `CB_COLOR0_INFO.FAST_CLEAR = 1` 且 `WillRenderTo` 不再标记待展开状态（`stateBuf[0] = 1`），导致着色器重绘出整块恒等于 `C` 的 `8x8` 像素块时被 GFX9 CB 硬件重新编码为非 TCC 兼容码 `0x20`，进而在未执行 `FAST_CLEAR_ELIMINATE` 的情况下被纹理缓存（TCC）直接采样返回 `(0, 0, 0, 1)`。**

### 1.3 修复结果
在 `-NRedDisplayFix` 现有的 `amdMtl_HWL_InitDeviceSettings` / `amdMtl_HWL_OverrideDeviceSettings` 核显 PCI ID 保护桩内追加 4 字节指令 `orb $0x02, 7(%rbx)`，仅对目标 Vega 核显置位驱动原生开关 **`disableNonTccFastColorClear = 1`**（`AMD_DeviceSettings` byte `+0x7` bit 1，第 57 位）：
- 完整保留 **`allowDCC = 1`**、**`allowDccTcCompatible = 1`** 以及 **`0/1` 常量的快速清屏**，不损失任何常规 DCC 带宽压缩收益；
- 仅拦截非 `0/1` 任意色清屏进入 `0x20` 寄存器清屏路径（改走直接写出 TC 兼容 DCC 数据的 `WillSlowClear`，同时省去首次采样前的 `FAST_CLEAR_ELIMINATE` 全屏展开 Pass）；
- 独立 Metal DCC 11 项矩阵测试黑像素数从 **`5504 / 5760`** 降至全部 **`0 / 5760`**；OpenCode Desktop 2.7.0 真实窗口连续 60 帧悬停测试异常帧从 **`10–46 / 60`（单帧最高 `14,528` 黑像素）** 降至 **`0 / 60`（`max_dark = 0`）**。

---

## 2. 排查与收敛过程

### 2.1 现场复现与渲染管线拆解
通过独立目录启动 OpenCode Desktop 2.7.0 并捕获悬停帧与渲染统计，结合对二进制中 Metal 着色器与管线描述符的审计，还原出触发故障的精确帧序列：

1. **持久化离屏场景纹理 `sceneTex`**：
   - 类型：`MTLTextureType2D`，`MTLPixelFormatBGRA8Unorm`，`MTLStorageModePrivate`，`usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead`（窗口尺寸 `>= 128x128`，满足 `amdMtl_IsDccSupported` 启用 TC 兼容 DCC 的全部条件）。
2. **第 0 帧（首帧全量渲染）**：
   - `renderPassDescriptor.colorAttachments[0].loadAction = MTLLoadActionClear`，`clearColor = C`（浅色 `#FAFAFA` / 深色 `#080808`），`storeAction = MTLStoreActionStore`；
   - 绘制全窗口 UI 后，通过 `damage_blit` 片段着色器调用 `source.read(uint2(gid), 0)`（纹理缓存 TCC 读取，非 CB 路径）将 `sceneTex` 拷贝至 `CAMetalDrawable`：首帧画面 **100% 正常**。
3. **第 `N` 帧（悬停/移出触发局部脏矩形重绘）**：
   - `loadAction = MTLLoadActionLoad`，`storeAction = MTLStoreActionStore`，设置 `setScissorRect(damageRect)`；
   - 先用纯色片段着色器在 `damageRect` 内重绘背景色 `C`（擦除上一帧的悬停态），再按需叠加悬停胶囊和 `fs_glyph_compact` 图标/文字 alpha 混合；
   - 紧接着 `damage_blit` 在 `damageRect` 内执行 `source.read()` 拷贝至 `CAMetalDrawable`：此时所有未被胶囊或图标触碰的纯背景 `8x8` 块在 `drawable` 中全部变成 `(0, 0, 0, 255)`。

### 2.2 排除干扰项：定位至单纹理 GFX9 DCC 状态机
为彻底排除 `WindowServer` 合成、`-NRedUMA` GART 分流、`CAMetalLayer` 交换链、多纹理视图别名（`MTLHeap` / `newTextureViewWithPixelFormat:`）等因素，编写独立无窗口 Objective-C++/Metal 最小复现器 `bisect_dcc_bug.mm`（仅分配单张 `MTLStorageModePrivate` 2D 纹理 + 单张读回纹理，运行耗时 `< 0.1 s`），构建 11 组对照矩阵（测试区域 `80x72 = 5,760` 像素，含 `4` 个 `8x8` 字形块共 `256` 像素、其余 `5,504` 像素为纯背景）：

| 用例编号与条件 | `MTLLoadActionClear` 颜色 | `MTLLoadActionLoad` 背景重绘色 | 修复前黑像素 (`dst_zeros`) | 关键推论 |
| :--- | :---: | :---: | :---: | :--- |
| **1. 同 CommandBuffer 连续两帧** | `#FAFAFA` | `#FAFAFA` | **`5504 / 5760`** | 无需窗口/交换链，单张纹理 100% 必现（`5760 - 4x64 = 5504`） |
| **2. 跨 CommandBuffer 提交等待后再 Load** | `#FAFAFA` | `#FAFAFA` | **`5504 / 5760`** | 并非跨 Pass 屏障缺失，GPU 完全空闲后再 Load 依然必现 |
| **3. 深色主题颜色** | `#080808` | `#080808` | **`5504 / 5760`** | 任意非 `0/1` 颜色均必现 |
| **4. 纯黑清屏 + `#FAFAFA` 局部重绘** | `(0, 0, 0, 1)` | `#FAFAFA` | **`0 / 5760`** | `0/1` TC 兼容快速清屏色不触发故障 |
| **5. 纯白清屏 + `#FAFAFA` 局部重绘** | `(1, 1, 1, 1)` | `#FAFAFA` | **`0 / 5760`** | 同上，锁定非 TCC 快速清屏分支 |
| **6. 无悬停胶囊、仅重绘同色背景+字形** | `#FAFAFA` | `#FAFAFA` | **`5504 / 5760`** | 与混合管线切换无关 |
| **7. Load Pass 不重绘背景、仅画字形** | `#FAFAFA` | *不重绘背景* | **`0 / 5760`** | 首帧 `Clear(#FAFAFA)` 已被正确展开为真实像素；故障发生在 **Load Pass 重新写出 `#FAFAFA`** 时 |
| **8. `BGRA8Unorm_sRGB` 格式** | `#FAFAFA` | `#FAFAFA` (linear) | **`5504 / 5760`** | sRGB 视图同样受影响 |
| **9. `512x512` 尺寸** | `#FAFAFA` | `#FAFAFA` | **`5504 / 5760`** | 正常启用 DCC 的常规尺寸均受影响 |
| **10. `128x128` 临界尺寸** | `#FAFAFA` | `#FAFAFA` | **`5504 / 5760`** | `amdMtl_IsDccSupported` 最小阈值即为 `>= 128` |
| **11. 清屏 `#FAFAFA` + 重绘异色 `#C8C8C8`** | `#FAFAFA` | `#C8C8C8` (`!= Clear`) | **`0 / 5760`** | **决定性证据**：只有当 Load Pass 写出的像素值**恰好等于历史 `ClearColor`** 时才会变黑 |

**用例 7 与用例 11 的组合直接揭示了物理本质**：
首帧 `Clear(#FAFAFA)` 的数据在首次采样时早已被正确展开进显存（用例 7 读回完全正常）；而在后续 `MTLLoadActionLoad` 中，只有当片段着色器向某个 `8x8` 块写出的 64 个像素**全部恒等于首帧曾经用过的 `clearColor`** 时（用例 1 vs 用例 11），硬件才把该 `8x8` 块压成了一个 TCC 读不出来的特殊码！

---

## 3. `AMDRadeonX5000MTLDriver` 二进制逆向分析

对共享缓存中 `AMDRadeonX5000MTLDriver`（参考 Tahoe RVA）的 DCC 与 `CompressionMgr` 状态机进行完整反汇编，串联出完整的硬件寄存器与驱动状态闭环：

### 3.1 GFX9 DCC 两种快速清屏编码的硬件差异
在 GFX9 CB（Color Block）与 TCC（Texture Cache）架构中，每个 `256 B` 数据块对应 1 字节 DCC 元数据：
1. **TC 兼容快速清屏码（`0x00 / 0x40 / 0x80 / 0xC0`）**：对应 `(0,0,0,0)`、`(0,0,0,1)`、`(1,1,1,0)`、`(1,1,1,1)` 四种固定常量。TCC 采样时可直接由元数据解码出常量颜色，无需读取像素内存，也无需依赖 CB 寄存器。
2. **非 TCC 兼容寄存器清屏码（`0x20`，`CLEAR_COLOR_REGISTER`）**：用于任意其他清屏色 `C`（如 `0xFAFAFAFA`）。实际颜色值保存在 CB 上下文寄存器 `mmCB_COLOR0_CLEAR_WORD0 / WORD1`（context reg `0x323 / 0x324`）中。**TCC 硬件没有访问 CB 上下文寄存器的通路**：
   - 若纹理在被 TCC 采样前未执行 CB 3D `FAST_CLEAR_ELIMINATE`（展开 Pass，将 `0x20` 块还原为显存中的真实 `0xFAFAFAFA` 像素并改写 DCC 元数据），TCC 遇到 `0x20` 元数据块会直接返回零向量 `(0, 0, 0, 1)`。

### 3.2 `amdMtl_HandleLoadActions` 中的非 TCC 快速清屏准入检查
在 `amdMtl_HandleLoadActions`（`RVA 0x24245`）处理 `MTLLoadActionClear` 时：
- 首先检查清屏色是否为 `0.0` 或 `1.0` 的四个分量组合；若是，则走 TC 兼容快速清屏。
- 若为任意非 `0/1` 颜色（如 `#FAFAFA`），在 `RVA 0x2462c..0x2464e` 检查设备设置项 **`disableNonTccFastColorClear`**：
  ```asm
  ; RVA 0x24638 (amdMtl_HandleLoadActions + 0x3f3)
  ; %rdx 指向 device + 0x8，其中 AMD_DeviceSettings 位于 device + 0x10 (即 0x8(%rdx))
  ; 因此 0xf(%rdx) 对应 AMD_DeviceSettings 偏移 +0x7 字节
  testb  $0x2, 0xf(%rdx)      ; 测试 AMD_DeviceSettings[7] & 0x02 (bit 57: disableNonTccFastColorClear)
  jne    0x246a0              ; 若置 1，跳过 WillFastColorClear，走 TC 兼容的常规清屏 (WillSlowClear)
  callq  amdMtl_GFX9_CompressionMgr_WillFastColorClear
  ```
- 默认初始化下 `AMD_DeviceSettings[7] & 0x02 == 0`，因此驱动调用 `WillFastColorClear`（`RVA 0x120844`）：将打包后的 `0xFAFAFAFA` 写入该纹理 `CompressionMgr` 显存状态页的 `stateBuf - 0xc88`（供后续加载到 `mmCB_COLOR0_CLEAR_WORD0/1`），并将待展开标志 `stateBuf[0]` 置为 `1`。

### 3.3 `CompressionMgr` 的 `flags & 0x10` 状态失配 Bug
当首帧随后执行 `damage_blit` 采样 `sceneTex` 时，`SubmitCondExpand`（`RVA 0x120b5c`）检测到 `stateBuf[0] == 1`，提交 `BuildExpandBuffer`（`RVA 0x1214c7`，`FAST_CLEAR_ELIMINATE`）将全图 `0x20` 块展开为真实 `#FAFAFA` 像素，并将 **`stateBuf[0]` 清零为 `0`**，但 **`stateBuf - 0xc88` 中的 `0xFAFAFAFA` 保持不变**。

真正致命的不一致发生在 `CompressionMgr_Create`（`RVA 0x12004c + 0x28a`）：对于拥有 `dccInfo` 的 TC 兼容 DCC 颜色纹理，驱动在初始化 `mgr->flags`（偏移 `+0x4c`）时置位了 bit 5（`0x20`），却**清除了 bit 4（`0x10 = 0`）**。这一标志位同时控制了后续 `MTLLoadActionLoad` 的两条关键路径：

1. **`WriteCBRegLoads`（`RVA 0x11ff96`）无条件重开硬件 `FAST_CLEAR` 编码**：
   - 在绑定渲染目标加载 CB 寄存器时，`WriteCBRegLoads` 先从 `stateBuf - 0xc88` 把历史清屏色 `0xFAFAFAFA` 装入 `mmCB_COLOR0_CLEAR_WORD0/1`；
   - 随后在 `+0x2b` 检查 `testb $0x10, %dil`（即 `mgr->flags & 0x10`）：
     - 若 `0x10` 为 `1`，驱动发射 `PKT3_COND_EXEC` 根据 `stateBuf[0]` 动态决定是否开启 `CB_COLOR0_INFO.FAST_CLEAR`；
     - **但因 `0x10` 为 `0`，驱动跳过 `COND_EXEC`，无条件将 `mmCB_COLOR0_INFO` 的 `FAST_CLEAR` 位（`0x2000`，bit 13）置为 `1`！**
   - 在 GFX9 CB 硬件中，当 `DCC_ENABLE = 1` 且 `FAST_CLEAR = 1` 时，CB 写出任意 `256 B`（`8x8`）压缩块时会自动比对该块 64 个像素是否全部等于 `CB_COLOR0_CLEAR_WORD0/1`（`0xFAFAFAFA`）：
     - 纯背景 `8x8` 块（64 像素全为 `#FAFAFA`）匹配成功，**被 CB 硬件当场重新编码为非 TCC 兼容 DCC 码 `0x20`**；
     - 含图标/字形/悬停胶囊的 `8x8` 块因至少有 1 个像素不等于 `#FAFAFA`，匹配失败，CB 正常写出普通 TC 兼容压缩/未压缩像素。
2. **`WillRenderTo`（`RVA 0x120a35`）漏置待展开标志 `stateBuf[0]`**：
   - 在同一次 `MTLLoadActionLoad` Pass 开始前，`WillRenderTo` 在 `+0x1c` 同样检查 `testb $0x10, %al`；
   - 因 `mgr->flags & 0x10 == 0`，函数直接跳过 `stateBuf[0] = 1` 的标记逻辑！
3. **最终采样崩溃闭环**：
   - Load Pass 结束后，`sceneTex` 的脏区纯背景块已被 CB 重新写成 `0x20` 元数据，而 `stateBuf[0]` 却依然是 `0`；
   - 紧随其后的 `SubmitCondExpand` 看到 `stateBuf[0] == 0`，认为纹理中不存在任何 `0x20` 块，直接跳过 `FAST_CLEAR_ELIMINATE`；
   - `damage_blit` 的 `source.read()` 通过 TCC 直接读取 `0x20` 块，硬件按规范返回 `(0, 0, 0, 1)`，完美形成围绕图标 `8x8` 网格镂空的黑色条带。

---

## 4. 修复方案设计与影响面评估

### 4.1 全模块指令扫描：确认 `disableNonTccFastColorClear` 的唯一性
对 `AMDRadeonX5000MTLDriver` 整个 `__text` 段做全量反汇编扫描后确认：
1. 在 `amdMtl_OverrideSettingsFromFile`（`RVA 0x11e614`）中，`AMD_DeviceSettings` 偏移 `+0x7` bit 1（64 位 flags 第 57 位，`0x0200000000000000ULL`）正是官方内置开关 **`disableNonTccFastColorClear`**；
2. 整个驱动二进制中，**仅有 `amdMtl_HandleLoadActions + 0x3f3`（`RVA 0x24638`：`testb $0x2, 0xf(%rdx)`）这一处读取该比特**，没有任何其他渲染、计算、视频或同步副作用。

### 4.2 为什么选择 `disableNonTccFastColorClear = 1` 而非全局关闭 DCC
对比三种候选干预点：

| 方案 | 作用位 | 对常规 DCC 带宽压缩的影响 | 对 `0/1` 快速清屏的影响 | 对非 `0/1` 清屏后采样的开销 | 结论 |
| :--- | :--- | :--- | :--- | :--- | :---: |
| 全局关闭 DCC | `allowDCC = 0` | **完全丧失**（全屏 4K/2.8K 带宽暴涨） | 丧失 | 无展开，但每次读写全带宽 | 拒绝 |
| 关闭全部快速清屏 | `allowFastColorClear = 0` | 保留 | **丧失**（常规黑/白/透明清屏退化） | 无展开 | 次优 |
| **仅禁用非 TCC 快速清屏（本方案）** | **`disableNonTccFastColorClear = 1`** | **100% 保留** | **100% 保留** | **省去 `FAST_CLEAR_ELIMINATE` 全屏展开 Pass** | **最优** |

当 `disableNonTccFastColorClear = 1` 时：
- 对于非 `0/1` 清屏色纹理，由于之后必然要作为 `ShaderRead` 被 TCC 采样，原本走 `0x20` 快速清屏在采样前也必须补跑一趟全纹理 `FAST_CLEAR_ELIMINATE` 3D Pass 把像素写回显存；改走 `WillSlowClear` 直接写出 TC 兼容 DCC 压缩块，不仅彻底阻断 `CB_COLOR0_CLEAR_WORD0/1` 被非 `0/1` 颜色污染，反而消除了额外的 `SubmitCondExpand` / `FAST_CLEAR_ELIMINATE` 调度开销。

### 4.3 零位移嵌入现有 `surface_sync_srd_shared_init.s` 尾桩
检查 Sonoma（Darwin 23，函数长 `218` 字节）、Sequoia（Darwin 24，`215` 字节）与 Tahoe（Darwin 25，`215` 字节）的 `amdMtl_HWL_InitDeviceSettings` 及 `amdMtl_OverrideDeviceSettings`：
- 三个大版本的 `AMD_DeviceSettings` 首 64 位布局完全一致（初始掩码均为 `0x050002c2ff70ddfe`，byte `+0x7` bit 1 均为 `disableNonTccFastColorClear`）；
- `tools/surface_sync_srd_shared_init.s` 在偏移 `166`（`Loverride`）处已建有共享尾桩：先调用原生配置读取函数 `amdMtl_OverrideDeviceSettings`，再用 `cmpl $<deviceID>, 0xc(%rsi)` 精确校验 32 位核显 PCI ID，原本仅执行 `andb $0xbf, 8(%rbx)`（`4` 字节）并在末尾留有 **18 字节（Tahoe/Sequoia）至 21 字节（Sonoma）的 `0x90` NOP 余量**。

在 PCI ID 保护块内紧跟追加 1 条 4 字节指令 `orb $0x02, 7(%rbx)`（机器码 `80 4B 07 02`）：

```asm
Loverride:                          // 固定偏移 166 (OverrideEntryInInit 不变)
    pushq %rbp
    movq %rsp, %rbp
    pushq %rbx
    pushq %rsi
    movq %rdi, %rbx
    callq amdMtl_OverrideDeviceSettings   // 重定位偏移 176 不变
    popq %rsi
    cmpl $0x1638, 0xc(%rsi)         // PCISite 偏移 184 不变（由生成器/解析器按机型替换）
    jne Loverride_done              // 75 08（由 75 04 增至 +8）
    andb $0xbf, 8(%rbx)             // 80 63 08 bf：关闭核显 SRD managed/VRAM 分配
    orb $0x02, 7(%rbx)              // 80 4b 07 02：置位 disableNonTccFastColorClear = 1
Loverride_done:
    popq %rbx
    popq %rbp
    retq
    .org 215, 0x90                  // 消耗 4 个尾部 NOP，总长仍严格等于 215 (Sonoma 为 218)
```

**架构优势**：
1. **零重定位偏移变化**：`SharedInitLinks` / `ResolverPatchedRefs0`（`103, 159, 176`）、`OverrideEntryInInit`（`166`）、`PCISite`（`184`）与补丁总长度（`215` / `218`）**一字节未动**。
2. **独显安全隔离**：32 位 `cmpl` 设备 ID 保护确保同进程内并存的 AMD 独立显卡（如 eGPU 或双显卡机型）100% 保持原生 `AMD_DeviceSettings` 不变。
3. **环境变量/文件覆盖后置生效**：尾桩位于 `amdMtl_OverrideDeviceSettings` 返回之后，无论外部配置如何覆盖，受管 Vega 核显的 `SrdShared` 与 `disableNonTccFastColorClear` 均稳定受控。

---

## 5. 离线回归与实机验收数据

### 5.1 离线机器码执行与 VPF / DVPF 全量回归
1. **原生 x86_64 机器码执行校验（`python3 tools/test_surface_sync_patch.py --from-headers`）**：
   - 覆盖 **Tahoe / Sequoia / Sonoma 全部 3 套系统载荷 x 6 款 Vega APU PCI ID（共 18 组）**；
   - 每组在可执行内存页中真实运行新旧 `InitDeviceSettings` 与 `OverrideDeviceSettings`：`9` 类设备 ID x `2,048` 组随机初始内存/寄存器扰动（`18,432` 用例/组）+ `2 x 65,536` 全 PCI ID 空间穷举（含 `settings[7] = 0x00` 与 `0xFD` 邻位保持校验），全部 **PASS**，严格证明仅目标核显的 `settings[8] & 0x40` 与 `settings[7] & 0x02` 改变，其余所有比特逐位恒等。
2. **VPF / DVPF 基线与实时共享缓存解析（26 项测试全绿）**：
   - `freeze_display_baseline.py` 登记的全部 **23 项** VPF / DVPF 清单、等价性、语义变体与基线测试：**23 / 23 PASS**；
   - `python3 tools/test_sequoia_section_compat.py`（`15.8.1 / 15.8.3` 96 项段布局与篡改拒绝回归）：**PASS**；
   - `python3 tools/test_patch_profiles.py`（Darwin 23 / 24 / 25 FVRC 热重放与脏页回退）：**PASS**；
   - `python3 tools/test_cache_section_live.py --display-only`（针对本机 macOS 26.7.3 真实共享缓存 `15efbec1...` 解析全部 6 款核显 ID）：**PASS**（`reads = 373`，`cpu_ms ≈ 0.40 ms`）；
   - `python3 tools/test_uma_profiles.py`：**PASS**。

### 5.2 实机重启验收对照（Cezanne `1002:1638`，macOS Tahoe 26.7.3）

重启加载新版 `NootedRed.kext`（UUID `9E2A3DED-07E4-3967-BD46-E32EE71CB340`）后，IORegistry 确认动态解析与事务补丁正常命中：
- `NRedSrdSharedDynamicApplied = 1`，`NRedSrdSharedWindowServerApplied = 1`
- `NRedDisplayRenderGroupState = 6`，`NRedDisplayVPFPlanState = 1`，`NRedUMAState = 5`

| 验收项目 | 修复前 | 修复后（本补丁） | 结果 |
| :--- | :---: | :---: | :---: |
| **`bisect_dcc_bug` 用例 1（`Clear #FAFAFA` -> 同 CB `Load #FAFAFA` + 字形）** | `5504 / 5760` 黑像素 | **`0 / 5760` 黑像素** | **PASS** |
| **`bisect_dcc_bug` 用例 2（`Clear #FAFAFA` -> 跨 CB `Load #FAFAFA` + 字形）** | `5504 / 5760` 黑像素 | **`0 / 5760` 黑像素** | **PASS** |
| **`bisect_dcc_bug` 用例 3（`Clear #080808` -> `Load #080808` 深色主题）** | `5504 / 5760` 黑像素 | **`0 / 5760` 黑像素** | **PASS** |
| **`bisect_dcc_bug` 用例 6/8/9/10（无胶囊 / sRGB / `512x512` / `128x128`）** | `5504 / 5760` 黑像素 | **`0 / 5760` 黑像素** | **PASS** |
| **`bisect_dcc_bug` 全部 11 项矩阵合计** | 7 项腐败 / 4 项正常 | **11 / 11 全部 `0 / 5760`** | **PASS** |
| **OpenCode Desktop 2.7.0 真实窗口顶部栏连续 60 帧悬停采样** | `10 / 60` 帧黑条（`max_dark = 9,792`，全窗口达 `14,528`） | **`0 / 60` 帧黑条（`max_dark = 0`）** | **PASS** |
