# 按端口 EDID 覆盖

部分显示器出厂 EDID 声明与实际使用不符（例如声明 10-bit 触发高负载深色深合成），但新版 macOS 不再读取用户态
`Overrides` 目录里的 `IODisplayEDID`，而 NootedRed 原先也不支持像 WhateverGreen 那样在 `config.plist` 中注入 EDID。
现在在 macOS 14、15、26 上，NootedRed 会从核显 PCI 节点的 `DeviceProperties` 读取按端口配置的 EDID，
兼容 `AAPL00,override-no-connect` 至 `AAPL05,override-no-connect`（及别名 `@0,override-no-connect` 至 `@5,override-no-connect`）。
`-NRedNoEDIDOverride` 关闭该功能，可用于对照测试。该功能无需开启 `-NRedDisplayFix` 或 `-NRedVideoFix`；
未检测到有效端口属性时不安装钩子。

## DAL 拦截与核验

X6000Framebuffer 通过内核 DAL 的 `dal_ddc_service_read_edid` 读取物理链路的本地 EDID，
随后在同一份 `ddc_service` 缓冲区上解析链路能力（色深、时序、扩展块）并向 IOKit 发布 `IODisplayEDID`。
补丁从当前驱动映像的指令中解析并双向核验 `AmdDalHelper` 的 `dal` 与 `pciDevice` 字段、
显示核心的链路表，以及 `ddc_service` 的长度、缓冲区偏移与 `2048` 字节容量上限。
任一结构偏移或容量核验不匹配时跳过安装。

补丁仅作用于 `NRed::ownsIGPU` 确认的当前核显，不修改并存的其他 AMD 显卡。
端口数据必须为 `128..2048` 字节且按 `128` 字节对齐的 `OSData`，包含标准 8 字节 EDID 头，
扩展块计数与总块数一致（`bytes[126] + 1 == blocks`），且每个 `128` 字节块的累加校验和为 `0`。
未通过校验的属性记录到拒绝掩码，不会被写入驱动缓冲。

钩子按 `dc_link` 持有的 `ddc_service` 指针匹配物理端口号：端口 `0`（内屏）允许在原生读取长度为 `0` 时回退注入；
端口 `1..5`（外接口）仅在物理链路已读回有效长度时替换 EDID，未连接显示器时保持返回 `0`，不伪造连接状态。

## 8-bit 像素格式修正

`AMDGFX9DCNDisplay::getPixelFormat()` 原先将 `ATIPixelMode::C_8_8_8_8` 误写为 `ATIPixelMode::C_8`，
导致 32bpp 8-bit 显示模式（`24-Bit Color ARGB8888`）漏入 `default` 并被标为 1 字节的 `ATIFormat::Luminance8`，
在关机退出 `WindowServer` 等回退使用 `hwSpecificInfo.format` 的路径下触发花屏。现已修正为 `C_8_8_8_8 -> ATIFormat::BGRA8`。

## 验证

```sh
ioreg -lw0 | grep -E 'NRedEDIDOverride|IODisplayEDID'
python3 tools/test_edid_override.py
python3 tools/test_edid_override.py --native /
```

| 属性 | 含义 |
| --- | --- |
| `NRedEDIDOverrideConfigured` | 已通过 EDID 校验并加载的端口位掩码（`bit N` 对应端口 `N`） |
| `NRedEDIDOverrideRejected` | 属性存在但格式、块数或校验和无效的端口位掩码 |
| `NRedEDIDOverrideState` | `1` 表示钩子已安装，`2` 表示驱动核验失败，`3` 表示函数路由失败 |
| `NRedEDIDOverrideApplied` | 已在实际 EDID 读取中完成替换的端口位掩码 |

`--native` 可重复指定含 `System/Library/Extensions` 的系统或 KDK 根目录，核验真实 `AMDRadeonX6000Framebuffer` 二进制的指令解析。
实机验收需核对目标端口的 `IODisplayEDID`、扫描输出格式及未配置外接口保持原生 EDID 不变。
