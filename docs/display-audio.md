# HDMI 和 DisplayPort 外接音频

[PR #23](https://github.com/steve12311/NootedRed/pull/23) 报告了外接显示器分配到高编号 DIG 后无声的问题。
在 macOS 14、15、26 上，NootedRed 默认检查 X6000Framebuffer 和 AppleGFXHDA 的原生实现。
`-NRedNoAudioFix` 关闭这两项适配和 [Renoir HDMI 唤醒音频恢复](boot-arguments.md#外接音频)。音频无需开启 `-NRedVideoFix` 或 `-NRedDisplayFix`。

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

## Renoir HDMI 唤醒后重连

在 macOS 15 正常启动且核显为 `1002:1636` 修订 `0xd8` 时，控制器唤醒回调记录已连接的 HDMI 端口。
[Issue #26](https://github.com/steve12311/NootedRed/issues/26#issuecomment-8120418897) 的两轮唤醒都有 I²C 失败，只有一轮销毁了音频引擎。
该轮重新插拔时，AppleGFXHDA 报告了第 1834、1835 行断言。在核验的 Sequoia 驱动中，这两个检查对应音频端点编号。

AppleGFXHDA 可以在控制器上电前把显示通知加入队列。若显示器重新匹配后关联表中仍缺少端点和引擎，驱动每 100 ms 异步检查一次，最多检查 20 次。
控制器恢复供电、音频驱动就绪且 HDMI 信号和端点属性有效后，若队列有积压，先请求原生工作线程处理。
若队列已空且端点和引擎仍缺失，向 AppleGFXHDA 补发一次 `kIOFBNotifyDisplayModeDidChange`。原生处理函数检查连接状态并决定是否创建引擎。
每次匹配最多请求处理一次积压、补发一次通知。显示器解绑、设备失效或控制器再次唤醒时，旧任务退出。
驱动不会阻塞真实拔线，也不会直接修改关联表。计数器说明见[启动参数](boot-arguments.md#外接音频)。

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

用 `--sequoia-wake ROOT` 可单独核验 macOS 15 的 X6000Framebuffer 唤醒回调和 AppleGFXHDA 关联表、消息队列与通知入口。
`--native` 可重复指定含 `System/Library/Extensions` 的 KDK 根目录。测试使用驱动副本核验指令与重定位。
独立构建可运行 `python3 tools/build_standalone_kext.py`，默认使用仓库中的 Lilu 和 MacKernelSDK，
也可通过 `--lilu`、`--sdk` 指向对应检出目录。产物位于 `build/standalone/NootedRed.kext`。

实机验收需分别测试 HDMI 直连、DP、主动转接器、双屏热插拔和睡眠唤醒。
记录系统版本、显示器、端口、实际输出设备和播放结果，并确认内屏属性不变。
钩子安装状态和离线测试无法证明实际出声。
