# AMD 和 EC 内屏亮度调档与 OSD（#24）

## 调档与渐变

系统每次接收一个亮度目标，PWM、AUX 和 EC 在驱动内逐步写到目标。系统回读、面板曲线、按键过滤与硬件过渡进度相互独立。驱动不对滑块取整，也不根据前后两个数值猜测按键。

### v2 为什么没有可见渐变

[反馈机的 v2 复测](https://github.com/steve12311/NootedRed/issues/24#issuecomment-7884608785)使用 BOE 09e5:0ae8、F19 和 AMD 背光。六次整档变化产生六条通知，档间通知为零。用户确认按键、横条和滑块同步，回顶时横条填满，同时指出档间没有可见渐变。

本机 AUO 06af:5895 使用 EC，在 macOS 26（25G429）上加载 v2 后，三次回顶时原生横条都填满了 451 像素。退出 BetterDisplay 后，正式测试的 30 次模拟调档均按预期变化。此前有一组三次快速模拟输入只触发一次调档。测试未覆盖实体键盘。

v2 的 `DisplayHasHardwareBrightnessSmoothing=1` 让 macOS 26 停止生成档间通知。该属性本身不会启动硬件过渡。EC 只写一次 WMI，AUX 请求 50 ms 的面板过渡。此前的通用版在 macOS 26 请求两帧 PWM 过渡，在旧系统请求零帧。两帧在 60 Hz 下约为 33 ms，在 165 Hz 下约为 12 ms。macOS 14、15、26 的 AMD 驱动中，`dc_link_set_backlight_level` 在匹配到的显示管线首字段为空时还会清零过渡参数。反馈机没有记录这个分支的执行情况。

### 驱动内的过渡

[BacklightRamp](../NootedRed/BacklightRamp.hpp) 在各后端的原生单位中插值，保留原有的档位端点、最小非零值和满量程。时长取决于后端收到不同目标的时间间隔。滑块和按键共用这套规则。

| 目标变化 | 计划时长 |
|---|---|
| 首次调节或间隔至少 96 ms | 96 ms |
| 同向间隔小于 96 ms | 间隔减 16 ms，最短 48 ms |
| 96 ms 内换向 | 48 ms |

独立调档立即下发第一个样本。过渡中收到新目标时，从上次成功写入的值重新计算，沿用已排定的下一次回调。相同目标不延长渐变。常规采样间隔为 16 ms，末尾两个间隔尽量均分。回调迟到时跳过错过的样本，剩余不足 8 ms 就直接写到端点。

- **PWM 和 AUX** 使用 [IOGraphics 提交显示参数](https://github.com/apple-oss-distributions/IOGraphics/blob/IOGraphics-599/IOGraphicsFamily/IOFramebuffer.cpp#L14998-L15055) 所在的 framebuffer 工作循环。过渡期间硬件自带的过渡时间为零。EC 接管、面板撤销或目标失效时，定时器停止写入。没有合适的工作循环时走同步路径，AUX 沿用 50 ms。
- **EC** 复用[独立工作循环](ec-backlight-rewrite.md)的探测定时器。首次调节若没有已写入的数值，先查询固件当前值。读取失败时直接提交目标。写入失败时取消定时器并停止后续写入。
- **启动恢复和熄屏** 直接写入。零亮度起步、硬件只差一个单位或定时器调度失败时也直接提交目标。

### 连按与换向回放

固定 96 ms 的 Smooth 版在本机 EC 上出现过一次反向后仍继续降亮。两降两升的前三个系统目标相隔 23 ms、43 ms。第一次升亮时，目标从 410 回到 572，EC 已写入的值仍为 608，因此还在向下调。此时系统档位已经正确回升。

[宿主回归测试](../tools/fixtures/ec-backlight-service.cpp.in) 回放这组通知间隔，并额外模拟一次定时器迟到 3 ms。自适应版本在首次升亮后的 16 ms 内已向上调节，每次回读均为最新系统目标。测试还覆盖 13 ms 换向、80 ms 连按、同值重发和回顶。通知间隔近似驱动输入时序，不能代替面板发光和原生 OSD 实测。若请求密集到换向目标仍在当前输出的同一侧，驱动只向最新目标靠近，不强行越过它。

### 本机 EC 实测

macOS 26.7.4（25G429）、AUO 06af:5895、EC 量程 800。退出 BetterDisplay 后，用模拟媒体键触发系统调档和原生 OSD。下表比较 Smooth 与 Adaptive 完整跑完相同 53 次输入的两轮记录，列出每组的中位数。单档计时从首次写入到末次写入。连续调档和换向计时从最后一条系统目标通知到 EC 的 `AppliedLevel` 到位。

| 场景 | Smooth | Adaptive |
|---|---:|---:|
| 独立调档（9 次，每次 7 个写入值） | 96.6 ms | 96.6 ms |
| 160 ms 连按（2 组） | 99.2 ms | 98.5 ms |
| 80 ms 连按和长按重复（4 组） | 102.2 ms | 69.1 ms |
| 60–80 ms 快速换向（3 组） | 104.1 ms | 50.7 ms |

Adaptive 首轮有一组 8 次输入只产生 4 次系统调档。前一组缺少升亮松键日志，随后 4 次按下有按键日志，却没有对应的系统亮度变化或通知。原因未确定。复测 53 次输入及追加的 5 组共 40 次快速换向均逐次对应。两轮合计 146 次输入，142 次有效调档均为 1/16，无档间通知。25 次回顶有一次未截到窗口，其余 24 张横条的最宽亮段均为 451 像素。

日志按本次启动筛选，避免不同启动的相对时间重叠。模拟输入绕过了实体键盘和 ACPI，EC 完成写入也不代表已测量面板发光强度。

## Unified 版现场记录

[视频反馈](https://github.com/steve12311/NootedRed/issues/24#issuecomment-7881288624)说明，等横条消失后单按可以正常调档，连续调节时会停顿或回跳。[录屏](https://github.com/user-attachments/assets/64a37e67-cf08-4fbd-919b-87c3db14d77d)约 17.5 秒到结尾，横条亮段在约 306–333 像素间变化，同一录屏里最长约 451 像素。视频与下面两轮测试分开录制，无法按时间戳逐键配对。

两轮均加载了 Unified 版 `F8BBAF79-EF5B-3F79-BDBF-EB384D720B3E`。BOE 内屏使用 F19，自动亮度已关，未检测到已接管的 EC 服务。两轮均显示 `DisplayHasHardwareBrightnessSmoothing=absent` 和 `DisplayServicesNeedsBrightnessSmoothing=true`。

| 日志 | 收到 / 转发按键 | 实际调档 | 亮度通知 | 三次回顶时每组最后到达的通知 |
| --- | ---: | ---: | ---: | --- |
| [第一轮](https://github.com/steve12311/NootedRed/issues/24#issuecomment-7882824856) | 7 / 7 | 6 | 60 | 0.98125、0.975、0.9875 |
| [第二轮](https://github.com/steve12311/NootedRed/issues/24#issuecomment-7882898259) | 6 / 6 | 6 | 60 | 0.98125、0.9875、0.975 |

每次调档均为 1/16，产生 10 条通知。六次回顶后系统读数都达到 1，控制中心都收到 1/1。独立监听器六次都在 1 之后收到较低的中间值。这个结果能解释已有横条的回跳。两轮慢按记录没有覆盖视频中的长按停顿。

本机 AUO 06af:5895 在同一版 Unified 下也出现了属性缺失。EC 就绪，亮度为 295/800。只读检查在采样开始和结束时都确认 IORegistry 原始字典、IOKit 返回的显示信息均缺少该键，软件平滑查询为 true。

## 为什么属性会丢失

Unified 只写入 AppleBacklightDisplay 的 `IODisplayAttributes`。Apple 的 [IOFramebuffer 实现](https://github.com/apple-oss-distributions/IOGraphics/blob/main/IOGraphicsFamily/IOFramebuffer.cpp#L11504-L11532)会缓存属性字典，再用它替换显示节点上的整份字典。[后续更新](https://github.com/apple-oss-distributions/IOGraphics/blob/main/IOGraphicsFamily/IOFramebuffer.cpp#L11688-L11709)从缓存合并新值，重连也会重新发布缓存。只写显示节点的键会在这条路径上丢失。本机 25G429 的 IOGraphicsFamily 二进制具有相同的调用和写入顺序。宿主回归测试按这个顺序复现了属性丢失。反馈机日志只记录了读取结果，没有记录内核覆盖时刻。

v2 通过 Lilu 在 IOGraphicsFamily 加载时解析 `IOFramebuffer::setDisplayAttributes`。仅对已识别的 AMD 内屏，在原函数保存字典前补入平滑属性。保留其余键和值，已正确设置的字典直接透传。解析失败时保留面板初始化路径，不引入启动时对 IOGraphicsFamily 的链接依赖。

## 统一调档

macOS 26 首次获取显示特性时会按厂商和产品号缓存结果。驱动在调用 AppleIntelPanel 的原始 `setDisplay` 前，把数值型 `DisplayHasHardwareBrightnessSmoothing=1` 写入 AMD 内屏的 `IODisplayAttributes`，显示器发布时复查。

通用版在 macOS 10.15、11–15 和 26 上共用该策略。目标是连接到 `AMDRadeonX6000_AmdRadeonFramebuffer` 的 `AppleBacklightDisplay`，不区分面板厂商、曲线或 `NRedECFix` 设置。外屏和其他显卡保持原样。

[旧版 IOGraphics](https://github.com/apple-oss-distributions/IOGraphics/blob/IOGraphics-558.3.1/IOGraphicsFamily/IOFramebuffer.cpp#L11417-L11459) 也接受直接传入的属性值对。通用版把成对的 UInt32 原始数据保留在字典的 `IODisplayAttributes` 键下，再补入平滑属性。遇到未知格式或无法复制时，原样交给系统处理。

宿主测试覆盖 Darwin 19–25 的属性替换、重连和 PWM、AUX、EC 输出。macOS 14（23J631）和 15（24H241）的系统镜像中均有平滑属性名和查询接口名，对应 KDK 中也有上述 framebuffer 函数。旧系统尚未实机验证，无法据此确定各版 CoreBrightness 的通知行为。

在 25G429 上，CoreBrightness 读到该值后会把一次普通调档作为单个目标提交。用独立进程给本机显示属性的副本加上此项后，分别从显示器和 framebuffer 调用 `IODisplayCreateInfoDictionary(..., 0x400)`，两次都在返回字典顶层读到了数值 1。该对照只验证属性传递。

## 满亮度时 OSD 为什么会有缺口

在本机 macOS 26.7.4（25G429、AUO 06af:5895、EC、自动亮度关闭）上，单次写入和平滑写入都可以将系统亮度设为 100%。两者的差别出现在亮度通知和已显示的控制中心横条上。此前本机打开自动亮度后出现过 93% 回落至 87% 的情况，那次系统读数也下降了。

本机运行着 BetterDisplay。模拟媒体键能调节亮度，但该轮没有采到原生控制中心横条，因此以下对照直接调用系统亮度接口并向 OSDManager 提交读回值，绕过键盘和 ACPI。每次从 15/16 升到顶，在同一个横条上交替做四组测试。约 350 ms 后截取横条窗口，统计进度条中心行的亮色像素。八次 DisplayServices 读数均为 1，EC 的 AppliedLevel 均为 800/800，控制中心收到的均为 1/1。

| 调用 | 每次升亮收到的通知数 | 四次填充宽度（像素） |
| --- | ---: | --- |
| `DisplayServicesSetBrightness(1.0)` | 1 | 451、451、451、451 |
| `DisplayServicesSetBrightnessSmooth(+0.0625)` | 10 | 428、417、417、434 |

在第二组平滑测试中，独立的 DisplayServicesClient 在约 1 ms 内依次收到 0.95625、1、0.99375、0.96250、0.98750、0.97500、0.98125、0.96875、0.95000、0.94375。上调过程中，较低的过渡值在满值之后到达。复核检查包时又做了一组，平滑通知最后到达的是 1，两种方式都画满。独立监听器与控制中心各自接收回调，不能假设二者逐条顺序相同。

另一个对照保持系统亮度不变。新建横条直接请求 1/1 时填满 451 像素。先显示 0.9375，再发两次 1/1，控制中心记下两次满值，横条仍停在 414 像素。相反，横条已显示时只改变系统亮度，不重发 OSD，也能从 414 更新到 451 像素。由此可见，已有横条的更新依赖亮度变化，重复发送满格 OSD 请求没有保证刷新。短时间内的乱序通知能解释本机的缺口和跳变。

## 曲线与启动亮度

故障机原始 IOReg 使用 F19，后续 [r4 记录](https://github.com/steve12311/NootedRed/issues/24#issuecomment-7737380030)使用 F18。仅补 F19 时，PNLF `_UID=18` 仍选用通用曲线。现在仅为 AMD 内屏 `09e5:0ae8` 补齐缺失的精确匹配表。F18 非零范围为 83–5273，F19 为 655–65403。两者保留熄屏值 0，在非零端点间按 CIE L* 等分 15 段。计算假设亮度与 PWM 占空比成正比，未用仪器校准面板。

[r5 记录](https://github.com/steve12311/NootedRed/issues/24#issuecomment-7739314234)中，10 次按键全部转发，80 ms 过滤器没有合并事件。亮度从 448 上调 3 档到 640，再下调 7 档到 192，每档 64。18 个采样点全部符合 F18 插值。例如 512 和 576 分别对应 1141 和 1450，过渡点 525 对应 `1141 + floor(13 × 309 / 64) = 1203`。此次 19 次异步执行没有新增失败，平均约 2.72 ms。该时间不含输入事件等待和屏幕响应。视频中接近满格时的停顿没有对应的亮度记录。

在本机 macOS 26（25G429，x86_64）上，BezelServices 读取当前亮度，普通按键按 1/16 取档，再调用 `DisplayServicesSetBrightnessSmooth` 并回读亮度更新 OSD。CoreBrightness 的 `displaySetBrightnessSmooth:` 可以将一次变化拆为最多 10 步。AppleBacklightExpert 将同一张 17 点表插值到 0–1024。没有发现热键专用的第二张 PWM 表。

- AppleIntelPanelA 可能在发布显示参数前请求满亮度。旧代码把 F18 的 5273 当作 65535 量程下的输入，PWM 只有满档的约 8%。现在从当前面板实际选中的 17 点表读取启动上限，只在本线程和对应 framebuffer 上使用。超出已知量程的保存值不再用于补足 `bksv`。显示器重新发布时更新变化的量程，同量程保留较新的请求。
- AMD 同步写入失败时，旧代码仍向后续读取返回失败的目标值。现在仅在请求值和量程仍匹配、EC 尚未接管时回滚。读回值仍是软件记录，不能证明硬件已达到该亮度。

## 实机验收

1. 在可回退的测试 EFI 中只更换 NootedRed。保留原有 PNLF、亮度键驱动和后端设置。AMD 机沿用 `NRedECFix=0`，已自动接管的 EC 机继续省略该参数。新版不使用 `-NRedAsyncBacklight`。
2. 退出接管亮度键的应用，内屏设为主屏。在测试包的 `Check` 目录执行 `/bin/sh Check-OSD.command`。从最高档单按降亮、半秒内单按升亮，等横条消失后再重复两次，共三轮。另测长按到底再回顶、途中换向、滑块停在非整档和唤醒后调光。
3. 对齐同一轮的系统读数、通知和画面。普通单按预期每档 64/1024，末档为 1024，DisplayServices 为 1。F18、F19 的线性上限分别为 5273、65403。EC 可从 `AppliedLevel` 对照 `Maximum`。
4. 在 macOS 26 上，核对开始和结束时的 `IORegistry smoothing`、`DisplayHasHardwareBrightnessSmoothing` 都为 1，软件平滑查询预期为 false。按三次降升、共六次有效整档计算，预期收到六条目标通知，`between 1/16 steps` 应为 0。该计数仅适用于普通整档，滑块和微调会产生合法的中间值。若系统读数停在 960，检查按键转发。若读数和通知都已到顶而横条仍有缺口，保留对应轮次与控制中心日志，进一步核对横条刷新。
5. 在中高亮度单按一档，观察屏幕亮度是否逐渐变化。EC 的 `AppliedLevel` 应出现多个同向硬件值，最后到达目标，系统通知仍应只有一条。PWM 和 AUX 的画面变化需要观察面板本身，录屏无法测出背光亮度。再测试过渡中反向和重复回顶，核对是否继续追赶旧目标。

检查工具只读。独立监听器记录回调到达顺序，轮询可能漏过瞬时状态。旧系统可能缺少查询接口、通知或日志，工具将不可用的项目标为 `unavailable`。控制中心收到 1/1 仅表示请求到达，EC 完成写入也无法测量面板实际发光强度。
