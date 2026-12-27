# HDMI 和 DisplayPort 外接音频

[PR #23](https://github.com/steve12311/NootedRed/pull/23) 报告了外接显示器分配到高编号 DIG 后无声的问题。
在 macOS 14、15、26 上，NootedRed 默认检查 X6000Framebuffer 和 AppleGFXHDA 的原生实现。
`-NRedNoAudioFix` 关闭这两项适配和 [Renoir HDMI 唤醒延迟](boot-arguments.md#外接音频)。音频无需开启 `-NRedVideoFix` 或 `-NRedDisplayFix`。

## 端点与原生驱动

X6000Framebuffer 按发射器编号查表生成 `audio-codec-info`。DC 可将另一编号的音频端点分配给该链路。
补丁从当前驱动的指令中解析链路数组、流状态、音频字段和 Pin 表，按 `port-number` 匹配物理链路。
只有 DC 成功分配资源后，才用该流的 `audio_inst` 选择原生 Pin 表项。分配恢复为原始端点时同步恢复原值。

只修改当前核显的外接口。内屏、归属不明的设备和同一物理口下无法区分的多个 MST 流保留原生属性。
热插拔时按注册表 ID 获取当前 framebuffer。若资源分配先于首次链路报告，只记录分配结果。
核显归属确认后，只有校验通过的 CTA 扩展明确声明音频时，才补充缺失的音频能力或解除转换器的音频屏蔽。
原生分配失败或没有可用端点时恢复本次修改。

AppleGFXHDA 沿用驱动原有的探测流程。补丁复制原表并为 `1002:15DE` 和 `1002:1637` 追加兼容配置。
两类原生工厂都必须能从 `AAE0` 分支到达预期的元类。对 `1002AA01` 编解码器，
仅在 `local_start` 的私有设备结构中选用该配置，不改写 PCI 配置空间或注册表中的设备 ID。
原生工厂负责创建 Function Group 和 Widget。旧系统或显式关闭新适配时保留原有兼容路径。
新适配未通过核验时跳过对应修改。

## 验证

```sh
ioreg -lw0 | grep -E 'NRedAudio|audio-codec-info|port-number|connector-type'
python3 tools/test_audio_fix.py
python3 tools/test_audio_fix.py --native /
```

| 属性 | 含义 |
| --- | --- |
| `NRedAudioFix` | 2 表示资源分配和链路报告钩子都已安装，0 表示未启用 |
| `NRedAudioNativeProfiles` | 1 表示已安装原生配置和设备属性适配，2 表示仅配置已安装，0 表示使用旧路径，`0xFFFFFFFF` 表示拒绝 |

用 `--sequoia-wake ROOT` 可单独核验 macOS 15 的 HDMI 唤醒回调。
`--native` 可重复指定含 `System/Library/Extensions` 的 KDK 根目录。测试使用驱动副本核验指令与重定位。
独立构建可运行 `python3 tools/build_standalone_kext.py`，默认使用仓库中的 Lilu 和 MacKernelSDK，
也可通过 `--lilu`、`--sdk` 指向对应检出目录。产物位于 `build/standalone/NootedRed.kext`。

实机验收需分别测试 HDMI 直连、DP、主动转接器、双屏热插拔和睡眠唤醒。
记录系统版本、显示器、端口、实际输出设备和播放结果，并确认内屏属性不变。
钩子安装状态和离线测试无法证明实际出声。
