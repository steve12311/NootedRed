# 用户态动态缓存匹配

macOS 14、15、26 共用 VPF 解析、计划和写入事务。启用方式及设备范围见 [多系统适配](macos-multi-os-compat.md)。

`UserSharedCache.hpp` 读取当前进程的 dyld 头、映像表及 Mach-O 段和节。`UserCacheResolver.hpp` 定位完整函数，核对原始字节和相对引用。FVRC 可复用函数位置，每次仍检查映像、映射、函数和引用。

Metal 拓扑解析验证初始化函数和原生向量，按当前进程中两个常量的地址重建载荷。Metal 的 SRD 同步与视频通过各自解析器生成补丁站点。OpenGL 在当前已验证的 4 KiB 驱动页内匹配完整代码块，核对引用目标与页内偏移。

共享缓存事务在当前进程的私有 COW 页写入并读回，最后恢复 RX。跨页事务失败时，回滚涉及的站点并恢复页面保护。已应用的完整载荷通过重复核验后可复用。

`test_patch_profiles.py` 覆盖三代系统的 SRD 参考数据与 FVRC。可用 `test_cache_section_live.py --major 24 --topology-only --cache <目录>` 只读检查 Darwin 24 的真实 Metal 缓存。
