# DVPF 显示基线

> 冻结基线：`31fcc872807ae06f59d99016dd5ef80d8996e8ec`；参考代码基线：`6fb1aa6df07243c44541cbd3ccf5371804c4a804`。
> 本文件由 `python3 tools/dvpf/freeze_display_baseline.py --write` 生成，不手工编辑。

本基线记录显示补丁字节、解析器、设备白名单、启动参数和源码哈希。
离线证据和用户态测试不改变运行时准入。

## 1. 不变量

- 显示修复由 `-NRedDisplayFix` 启用。
- OpenGL 只修改当前已验证的 4 KiB 页内完整块；Metal 只使用当前 task 的 `vm_map` 和私有 COW 页；
  内核 GFX/DCN 不套用用户态事务。
- 本基线中的 `Applied` 标记不等同于 GPU 执行或 HDR 显示已验收。

## 2. 源码与夹具快照

| 文件 | SHA-256 |
| --- | --- |
| `NootedRed/AMDGFX9DCNDisplay.cpp` | `ba9837256a05d4c2c12bdd986c6e061fb143404a59806fccec274f97d81db149` |
| `NootedRed/KernelDisplayEvidence.cpp` | `cfb1861b6ecf5d05363910c7e5157b0c977e29c784c1d364fb35675474589cea` |
| `NootedRed/KernelDisplayEvidence.hpp` | `ccc2b6c1e0f006073bfe58909f088dd74a9c1e21e689be0561f389ac19591895` |
| `NootedRed/MetalTopology.cpp` | `11a6d56748154ae0aae156a37fa26943646d2508ce4aa512e0083a124c2a452a` |
| `NootedRed/MetalTopologyOriginal.inc` | `88a35765f9ef58f022b0443283167fd847904367cf82e281778b028776364f38` |
| `NootedRed/MetalTopologyPayload.s` | `3cb782671b34b75fb17155bc2c136fc5e28baf08e8b9b6e1803f0ee70c6f2d11` |
| `NootedRed/NRed.cpp` | `3c537bc30122fe58e4677acdd740c2adaf63f254f88bc14fd46ec4eade46c92a` |
| `NootedRed/UserCacheResolver.hpp` | `c209231f0ad91756fbbc94e92a7fa5e2e637ae76e51f8bf893c4d8c53c211691` |
| `NootedRed/UserOpenGL.cpp` | `f39c16c70b2d895fd761648fca9aedfac6f9dea1612e4416c4779b24da856666` |
| `NootedRed/UserOpenGLData.hpp` | `3dbb1516a4c2e0241d83943ff2ba03d268e42c5d35beb0c07dfff46238be36a4` |
| `NootedRed/UserOpenGLResolver.hpp` | `1575bfd3aba76d67d4cf3356f2cec38fa5b873c42d3779012f781c2c3ad20bc9` |
| `NootedRed/UserPatchCoordinator.cpp` | `65755f3abdfce7509be7d825fd22debedf4187e573f7fa7772ea83324bbdca50` |
| `NootedRed/UserPatchCoordinator.hpp` | `f1d02c5a0977d016f18a4fd2d5991deb242ebf364c4b119b901cafbe93dd7452` |
| `NootedRed/UserPatchMapGate.hpp` | `6d0b86ad16a7453f85f4e03a087eeb6e7ee6c557deaa51648a951e492f8144c0` |
| `NootedRed/UserPatchMemory.hpp` | `aed903b82c278a2a5eeac726f9eb39cda2877f8d74d1574cabf291e42571335b` |
| `NootedRed/UserPatchProfiles.hpp` | `2cc244407c13023c0cb7b85d519a55939472ecbfdcd8e4705083ac392c06a4b1` |
| `NootedRed/UserSequoiaSurfaceData.hpp` | `d1df8c5ccfc558701453f56fc9818711658329b25031d8376b26fa102a524140` |
| `NootedRed/UserSharedCache.hpp` | `b70f6bcf15a994ca010ef7c11bd667b0a2abed158c7672a00c6fb8964ec39aac` |
| `NootedRed/UserSonomaSurfaceData.hpp` | `fdbb08d444e5de281966fc879dc5462c18b571a188141a925072483bd30d2945` |
| `NootedRed/UserSurfaceSync.cpp` | `e3cb031e098033fbbd235e7f4f777e8c6e3025b3920272f387a2606fea799f54` |
| `NootedRed/UserSurfaceSyncData.hpp` | `851fd132ea4320e5c2a6ce862b72c30e04eef06824384af0383a63fd77f5ddda` |
| `NootedRed/UserSurfaceSyncResolver.hpp` | `abf2db785329ff6ad60b7454bfbae6f73ba3de3352b606a418faa04353b07e41` |
| `NootedRed/UserVideoDecode.cpp` | `18f054718ad87ebc4614d304ae1e3a507d00534270ed6b65facc92c04c2b6612` |
| `NootedRed/VPF/DisplayDependencyPlanner.hpp` | `6561a41b694dd146cb9226b6be51664473aac34bd8decf2aa7b41a0daff3623b` |
| `NootedRed/VPF/DisplayManifestData.hpp` | `1cc0e7d9cb2b5bdbf59cb7ef8e459673eeeaffe0c8b0fff5fe3075b53453d53c` |
| `NootedRed/VPF/DisplayPlan.hpp` | `36e0e3606ebb4ae6ca6a1f67d4443183306b052e3d2ed92164bb817582cddc93` |
| `NootedRed/VPF/DisplayPlanAdapters.hpp` | `c811f717d97356c911a9bdb8c8921ac0a57ea4d27eb9e9a335d12b9bbe60288a` |
| `NootedRed/VPF/DisplayRuntime.hpp` | `94c60fc947880fd587bd42ff1be12bdd167bcfd333f071fd8438dec269827be4` |
| `NootedRed/VPF/GLManifestData.hpp` | `794819592fb3fa2ae99c2b988871bebe398331ea9161df14dc342d51e70f537d` |
| `NootedRed/VPF/MetalTransactionExecutor.hpp` | `db17db74348da5cf6603d2807fc11c7f9d88f307e4cd344b954cbc190e8936ca` |
| `NootedRed/VPF/PatchManifestData.hpp` | `41b916ca948f4d614800557a25d8324db8251919e79d3ecb30eea0943c74926a` |
| `NootedRed/VPF/ResolutionIdentity.hpp` | `d44dc4d6ded375eb9d098212a4386808eaff8a59330f18adadebdb734385045c` |
| `NootedRed/VPF/ValidatedPageBackend.hpp` | `cebf064c4df273a3d03005553bffc83c07aca6cf16d066dd3eef98830fa53806` |
| `NootedRed/VPF/VerifiedPatchPlan.hpp` | `f21f84aff90a12f02c0af3157dafde7a9956f51af30d58a916a435bd62b5d7d4` |
| `NootedRed/X5000.cpp` | `eaca22ce14586312e66f226850dc191302f2ab14ca53c593fef24ab62f07e47c` |
| `NootedRed/X6000FB.cpp` | `aefd17aaf24fcfdad36b93e4401707fbbed3414544b5478c99075354b33e41e3` |
| `tools/build_cache_section_targets.py` | `3188ba2e853707a216e39172fffeea0a30ea07ef8c790f481a6fd1d43c8a3b90` |
| `tools/build_opengl_patch.py` | `25f9eab83c8a763818e47b9b011585461d5fd135fef20d3723271ec3593010fd` |
| `tools/build_sequoia_surface.py` | `d7556ece7fdf3baa30a574e852650891af37449b23fbce98522c9b18e9e0024a` |
| `tools/build_surface_sync_patch.py` | `851cb767841a7dae0f1458e71adfb5b0728fb833436116ffb6cbd81eb9d86387` |
| `tools/dvpf/gl_page_adapter_probe.cpp` | `c5d5a60004a396db489ba7eea39f3463347eedee84f79222b9cafb11a8f1fce8` |
| `tools/fixtures/legacy-compat.json` | `c59c3925a90a17da3b25c3cebf9ed34932ff856e2041c0e2a415953f3000ff21` |
| `tools/fixtures/opengl-compat.json` | `cbe418db23e8192a25378ff522424f0e370e8e38482c0476279a222afc0e15ff` |
| `tools/fixtures/sequoia-compat.json` | `53b8306441c64d2b121303e473aca0c1b98382036de4e6a3882628fc1173dfed` |
| `tools/fixtures/sequoia-surface-15.8.1.json` | `66ccd5c98233440e547e6bdd00c795a7c2021455601ea80d3df74a66a1001d69` |
| `tools/fixtures/sequoia-surface-15.8.3.json` | `47f1aba0a67ab045af9d08eaef9e8c6befd449b7ed6cef39312b30ed40559736` |
| `tools/fixtures/sequoia-video-15.8.3.json` | `205dbacd1ae6f2ab4d7b6efb3e5f1284c12bbf22a9384c2602ebadaff15dba69` |
| `tools/import_legacy_compat.py` | `c224afd9a8dfc3874f30ec507c1c70f3d4d217687b4fb152f871c2dc8569b822` |
| `tools/vpf/analyze_display_variants.py` | `7b2d181b25f423758da3d93b852de38c29b93b599a91cdd90ef470941484e0d9` |
| `tools/vpf/build_gl_evidence.py` | `63d8f97b22f422ca94ce6e2168dd40ebcd391d27c0cb1a587ca0ee6ba2f96fb1` |
| `tools/vpf/display_semantics.py` | `62bc0b0ddbcb0e55ff079b10e6e4e150e5e936875d79e1b1df19c2944cf8ae87` |
| `tools/vpf/gl_dynamic_variants_probe.cpp` | `15ad68ce5f6e5e8b1cb8be10534495b2a3f3e64e00f236ac0d2e94de0528ff3a` |
| `tools/vpf/gl_evidence.py` | `083a7c89d2d186299b6503cff51b6f175ec52668bb6254057faba4322a59f55f` |

## 3. 启动参数与诊断属性

- 启用：`-NRedDisplayFix`
- 停用：`-NRedImmediateSync`, `-NRedSrdShared`

显示路径当前发布的属性（仅诊断，不代表安装成功）：

- `NRedCacheSectionRevision`
- `NRedDisplayFixEnabled`
- `NRedDisplayFixVersion`
- `NRedDisplayMetalTopologyGroupState`
- `NRedDisplayMetalTopologyRejectReason`
- `NRedDisplayPlannerEnabled`
- `NRedDisplayPlannerRejected`
- `NRedDisplayPlannerRequested`
- `NRedDisplayPlannerRevision`
- `NRedDisplayRenderGroupState`
- `NRedDisplayVPFPlanSites`
- `NRedDisplayVPFPlanState`
- `NRedDisplayVPFPlanVerified`
- `NRedFVRCCacheReady`
- `NRedFVRCDisplayCold`
- `NRedFVRCDisplayHot`
- `NRedFVRCEnabled`
- `NRedFVRCHotTotal`
- `NRedFVRCMappingReject`
- `NRedHWEngineAllocFailed`
- `NRedImmediateSyncApplied`
- `NRedImmediateSyncDynamicApplied`
- `NRedImmediateSyncDynamicMatched`
- `NRedImmediateSyncDynamicReads`
- `NRedImmediateSyncDynamicRejected`
- `NRedImmediateSyncLastError`
- `NRedImmediateSyncRejectSkips`
- `NRedImmediateSyncRejected`
- `NRedImmediateSyncRequested`
- `NRedImmediateSyncWindowServerApplied`
- `NRedImmediateSyncWindowServerPID`
- `NRedKernelComputeVTable`
- `NRedKernelDisplayEvidenceRevision`
- `NRedKernelFlipFormat0`
- `NRedKernelFlipFormat1`
- `NRedKernelFlipFormat2`
- `NRedKernelFlipFormat3`
- `NRedKernelFlipPitch0`
- `NRedKernelFlipPitch1`
- `NRedKernelFlipPitch2`
- `NRedKernelFlipPitch3`
- `NRedKernelFlipRotation0`
- `NRedKernelFlipRotation1`
- `NRedKernelFlipRotation2`
- `NRedKernelFlipRotation3`
- `NRedKernelFlipWaitCount`
- `NRedKernelFlipWaitMax`
- `NRedKernelFlipWaitTotal`
- `NRedKernelFramebufferDarwin`
- `NRedKernelFramebufferFlags`
- `NRedKernelGFX9Attributes`
- `NRedKernelGFX9DeviceID`
- `NRedKernelGFX9FbOffsetHigh`
- `NRedKernelGFX9FbOffsetLow`
- `NRedKernelGFX9Revisions`
- `NRedKernelKextError`
- `NRedKernelKextValid`
- `NRedKernelScanoutChanges`
- `NRedKernelScanoutFormat0`
- `NRedKernelScanoutFormat1`
- `NRedKernelScanoutFormat2`
- `NRedKernelScanoutFormat3`
- `NRedKernelScanoutSwizzle0`
- `NRedKernelScanoutSwizzle1`
- `NRedKernelScanoutSwizzle2`
- `NRedKernelScanoutSwizzle3`
- `NRedKernelX5000KextSize`
- `NRedKernelX5000KextUUID0`
- `NRedKernelX5000KextUUID1`
- `NRedKernelX5000KextUUID2`
- `NRedKernelX5000KextUUID3`
- `NRedKernelX5000SourceVersionHigh`
- `NRedKernelX5000SourceVersionLow`
- `NRedKernelX6000FBKextSize`
- `NRedKernelX6000FBKextUUID0`
- `NRedKernelX6000FBKextUUID1`
- `NRedKernelX6000FBKextUUID2`
- `NRedKernelX6000FBKextUUID3`
- `NRedKernelX6000FBSourceVersionHigh`
- `NRedKernelX6000FBSourceVersionLow`
- `NRedMetalTopologyApplied`
- `NRedMetalTopologyEnabled`
- `NRedMetalTopologyWeatherPID`
- `NRedOpenGLBackends`
- `NRedOpenGLDynamicApplied`
- `NRedOpenGLEnabled`
- `NRedOpenGLHwInfoGroupState`
- `NRedOpenGLPageLocal`
- `NRedOpenGLRejected`
- `NRedOpenGLRestoreFailed`
- `NRedOpenGLRevision`
- `NRedOpenGLTopologyApplied`
- `NRedOpenGLVPFEvidenceMask`
- `NRedOpenGLVPFManifestMask`
- `NRedOpenGLVPFPlanVerified`
- `NRedOpenGLVPFRevision`
- `NRedOpenGLVerifyAllocationFailed`
- `NRedOpenGLVerifyEnabled`
- `NRedOpenGLVerifyObserved`
- `NRedOpenGLVerifyRejected`
- `NRedOpenGLVerifyRestored`
- `NRedOpenGLWriteRejected`
- `NRedPatchCoordinatorDisplay`
- `NRedPatchCoordinatorEnabled`
- `NRedPatchCoordinatorPeak`
- `NRedPatchCoordinatorRejected`
- `NRedPatchCoordinatorRevision`
- `NRedPatchCoordinatorSkipped`
- `NRedPatchCoordinatorSkippedRuns`
- `NRedPatchCoordinatorVideo`
- `NRedRBPlusABIOriginal`
- `NRedRBPlusABIRevision`
- `NRedRBPlusABIState`
- `NRedRejectedCacheTable`
- `NRedSharedRegionStackRevision`
- `NRedSrdSharedApplied`
- `NRedSrdSharedEnabled`
- `NRedSrdSharedWindowServerApplied`
- `NRedSrdSharedWindowServerPID`

## 4. 设备白名单

来自 `NRed.cpp` 的 APU 分类：

`0x1638`, `0x15D8`, `0x15DD`, `0x15E7`, `0x1636`, `0x164C`

## 5. 显示功能清单

MetalTopology 的 1 个站点由 VPF 在运行时生成，清单记录函数内位置和 281 字节的上限。

| 功能 | Domain | Group | Darwin | Device | Evidence | 站点模板 | 最大字节 | 来源 |
| --- | --- | --- | --- | ---: | --- | ---: | ---: | --- |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 23 | 0x15D8 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 23 | 0x15DD | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 23 | 0x15E7 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 23 | 0x1636 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 23 | 0x1638 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 23 | 0x164C | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 24 | 0x15D8 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 24 | 0x15DD | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 24 | 0x15E7 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 24 | 0x1636 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 24 | 0x1638 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 24 | 0x164C | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 25 | 0x15D8 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 25 | 0x15DD | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 25 | 0x15E7 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 25 | 0x1636 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 25 | 0x1638 | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `OpenGLHwInfo` | OpenGLValidatedPage | GLHwInfo | 25 | 0x164C | FullPageLocalBlock | 1 | 281 | `UserOpenGLData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 23 | 0x15D8 | FullFunctionWithRefs | 2 | 218 | `UserSonomaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 23 | 0x15DD | FullFunctionWithRefs | 2 | 218 | `UserSonomaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 23 | 0x15E7 | FullFunctionWithRefs | 2 | 218 | `UserSonomaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 23 | 0x1636 | FullFunctionWithRefs | 2 | 218 | `UserSonomaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 23 | 0x1638 | FullFunctionWithRefs | 2 | 218 | `UserSonomaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 23 | 0x164C | FullFunctionWithRefs | 2 | 218 | `UserSonomaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 24 | 0x15D8 | FullFunctionWithRefs | 2 | 215 | `UserSequoiaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 24 | 0x15DD | FullFunctionWithRefs | 2 | 215 | `UserSequoiaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 24 | 0x15E7 | FullFunctionWithRefs | 2 | 215 | `UserSequoiaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 24 | 0x1636 | FullFunctionWithRefs | 2 | 215 | `UserSequoiaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 24 | 0x1638 | FullFunctionWithRefs | 2 | 215 | `UserSequoiaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 24 | 0x164C | FullFunctionWithRefs | 2 | 215 | `UserSequoiaSurfaceData.hpp` |
| `MetalSrdShared` | MetalSharedCache | MetalRenderCore | 25 | 0x0000 | ExactStaticPayload | 2 | 215 | `UserSurfaceSyncData.hpp` |
| `KernelGFX9Capabilities` | KernelGraphics | KernelGFX9 | 23/24/25 | 0x0000 | KernelSymbolAndABI | 0 | 0 | `X5000.cpp` |
| `KernelDCNScanout` | KernelFramebuffer | KernelScanout | 23/24/25 | 0x0000 | KernelSymbolAndABI | 0 | 0 | `X6000FB.cpp` |
| `KernelFramebuffer` | KernelFramebuffer | KernelScanout | 23/24/25 | 0x0000 | KernelSymbolAndABI | 0 | 0 | `AMDGFX9DCNDisplay.cpp` |
| `MetalTopology` | MetalSharedCache | MetalTopology | 23/24/25 | 0x0000 | FullFunctionWithRefs | 0 | 281 | `MetalTopologyOriginal.inc` |

## 6. 补丁站点与字节摘要

站点顺序与生成头一致；完整原始/替换字节见基线 JSON。OpenGL 站点另记录参考页范围与
相对引用目标；Metal 站点的完整函数/段节证据由 `VPF::ManifestData` 和
`tools/vpf/fixtures/baseline.json` 保存。

| Key | # | 文件/函数偏移 | 大小 | 原始 SHA-256 | 替换 SHA-256 | 函数 | 指令偏移 | 页范围 |
| --- | ---: | ---: | ---: | --- | --- | ---: | ---: | --- |
| `OpenGLHwInfo` | 0 | `0xEAEB` | 281 | `d74d8467eeed3a78` | `7d093cfae7c33e82` | 0 | `0x10F` | 0xE000+0xAEB |
| `OpenGLHwInfo` | 0 | `0xEAEB` | 281 | `d74d8467eeed3a78` | `21a3495cdc74b2a6` | 0 | `0x10F` | 0xE000+0xAEB |
| `OpenGLHwInfo` | 0 | `0xEAEB` | 281 | `d74d8467eeed3a78` | `d4f93cf2da33f931` | 0 | `0x10F` | 0xE000+0xAEB |
| `OpenGLHwInfo` | 0 | `0xEAEB` | 281 | `d74d8467eeed3a78` | `fa61dc67f0d5646c` | 0 | `0x10F` | 0xE000+0xAEB |
| `OpenGLHwInfo` | 0 | `0xEAEB` | 281 | `d74d8467eeed3a78` | `fc45f6b697849e61` | 0 | `0x10F` | 0xE000+0xAEB |
| `OpenGLHwInfo` | 0 | `0xEAEB` | 281 | `d74d8467eeed3a78` | `5ece27181403654f` | 0 | `0x10F` | 0xE000+0xAEB |
| `OpenGLHwInfo` | 0 | `0xE04F` | 281 | `70b8f6fb586f9ddd` | `26ef26a0a877c7bd` | 0 | `0x10F` | 0xE000+0x4F |
| `OpenGLHwInfo` | 0 | `0xE04F` | 281 | `70b8f6fb586f9ddd` | `42ff52d889d1885f` | 0 | `0x10F` | 0xE000+0x4F |
| `OpenGLHwInfo` | 0 | `0xE04F` | 281 | `70b8f6fb586f9ddd` | `5c2d2e1e2a19d5f3` | 0 | `0x10F` | 0xE000+0x4F |
| `OpenGLHwInfo` | 0 | `0xE04F` | 281 | `70b8f6fb586f9ddd` | `a4f169914ad76543` | 0 | `0x10F` | 0xE000+0x4F |
| `OpenGLHwInfo` | 0 | `0xE04F` | 281 | `70b8f6fb586f9ddd` | `6ed722441c88a293` | 0 | `0x10F` | 0xE000+0x4F |
| `OpenGLHwInfo` | 0 | `0xE04F` | 281 | `70b8f6fb586f9ddd` | `4f5fe6c220fa0104` | 0 | `0x10F` | 0xE000+0x4F |
| `OpenGLHwInfo` | 0 | `0xE08F` | 281 | `317d6fe26f4ee748` | `2154db420dff7e1c` | 0 | `0x10F` | 0xE000+0x8F |
| `OpenGLHwInfo` | 0 | `0xE08F` | 281 | `317d6fe26f4ee748` | `5b8afd308f1e5116` | 0 | `0x10F` | 0xE000+0x8F |
| `OpenGLHwInfo` | 0 | `0xE08F` | 281 | `317d6fe26f4ee748` | `8fbd1bf7aa0333a5` | 0 | `0x10F` | 0xE000+0x8F |
| `OpenGLHwInfo` | 0 | `0xE08F` | 281 | `317d6fe26f4ee748` | `4982dc67b6fd7917` | 0 | `0x10F` | 0xE000+0x8F |
| `OpenGLHwInfo` | 0 | `0xE08F` | 281 | `317d6fe26f4ee748` | `ac1a584af072a963` | 0 | `0x10F` | 0xE000+0x8F |
| `OpenGLHwInfo` | 0 | `0xE08F` | 281 | `317d6fe26f4ee748` | `0a9b0c07000e0042` | 0 | `0x10F` | 0xE000+0x8F |
| `MetalSrdShared` | 0 | `0x30360AF0C` | 218 | `6c07c3b8b5a86282` | `05192a36ebb2b091` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30360AFE6` | 10 | `a115f28f757f5f54` | `48290264a90b83ce` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30360AF0C` | 218 | `6c07c3b8b5a86282` | `b9f67ee3f4a7612c` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30360AFE6` | 10 | `a115f28f757f5f54` | `48290264a90b83ce` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30360AF0C` | 218 | `6c07c3b8b5a86282` | `cee5159b8bda84dd` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30360AFE6` | 10 | `a115f28f757f5f54` | `48290264a90b83ce` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30360AF0C` | 218 | `6c07c3b8b5a86282` | `b1702a1263719542` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30360AFE6` | 10 | `a115f28f757f5f54` | `48290264a90b83ce` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30360AF0C` | 218 | `6c07c3b8b5a86282` | `40a76b255f9a45e5` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30360AFE6` | 10 | `a115f28f757f5f54` | `48290264a90b83ce` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30360AF0C` | 218 | `6c07c3b8b5a86282` | `91d831f1eac8b617` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30360AFE6` | 10 | `a115f28f757f5f54` | `48290264a90b83ce` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30886C85C` | 215 | `54ebf2cfa0983975` | `a3bf1a6b2e89dbc3` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30886C933` | 10 | `580a055bd41ed3f1` | `5497793b124348f1` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30886C85C` | 215 | `54ebf2cfa0983975` | `d16d22746fe687ce` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30886C933` | 10 | `580a055bd41ed3f1` | `5497793b124348f1` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30886C85C` | 215 | `54ebf2cfa0983975` | `9b47e23146e92dd3` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30886C933` | 10 | `580a055bd41ed3f1` | `5497793b124348f1` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30886C85C` | 215 | `54ebf2cfa0983975` | `8d4e9cdadbe4f2f5` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30886C933` | 10 | `580a055bd41ed3f1` | `5497793b124348f1` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30886C85C` | 215 | `54ebf2cfa0983975` | `be82213096f5b1da` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30886C933` | 10 | `580a055bd41ed3f1` | `5497793b124348f1` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x30886C85C` | 215 | `54ebf2cfa0983975` | `01baca80019cab60` | 0 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x30886C933` | 10 | `580a055bd41ed3f1` | `5497793b124348f1` | 1 | `0x0` |  |
| `MetalSrdShared` | 0 | `0x310D73A28` | 215 | `886322b1d50af710` | `8e8b5401b13b4cd2` | 4294967295 | `0x0` |  |
| `MetalSrdShared` | 1 | `0x310D73AFF` | 10 | `8944785f90985578` | `5497793b124348f1` | 4294967295 | `0x0` |  |

OpenGL 相对引用（原生/已修复）：

- `OpenGLHwInfo/Darwin23/0x15D8`：原生 [332→0xF0520, 407→0xF0510, 468→0xF0510]；已修复 [360→0xF0520, 384→0xF0510]
- `OpenGLHwInfo/Darwin23/0x15DD`：原生 [332→0xF0520, 407→0xF0510, 468→0xF0510]；已修复 [360→0xF0520, 384→0xF0510]
- `OpenGLHwInfo/Darwin23/0x15E7`：原生 [332→0xF0520, 407→0xF0510, 468→0xF0510]；已修复 [360→0xF0520, 384→0xF0510]
- `OpenGLHwInfo/Darwin23/0x1636`：原生 [332→0xF0520, 407→0xF0510, 468→0xF0510]；已修复 [360→0xF0520, 384→0xF0510]
- `OpenGLHwInfo/Darwin23/0x1638`：原生 [332→0xF0520, 407→0xF0510, 468→0xF0510]；已修复 [360→0xF0520, 384→0xF0510]
- `OpenGLHwInfo/Darwin23/0x164C`：原生 [332→0xF0520, 407→0xF0510, 468→0xF0510]；已修复 [360→0xF0520, 384→0xF0510]
- `OpenGLHwInfo/Darwin24/0x15D8`：原生 [332→0xEDEE0, 407→0xEDED0, 468→0xEDED0]；已修复 [360→0xEDEE0, 384→0xEDED0]
- `OpenGLHwInfo/Darwin24/0x15DD`：原生 [332→0xEDEE0, 407→0xEDED0, 468→0xEDED0]；已修复 [360→0xEDEE0, 384→0xEDED0]
- `OpenGLHwInfo/Darwin24/0x15E7`：原生 [332→0xEDEE0, 407→0xEDED0, 468→0xEDED0]；已修复 [360→0xEDEE0, 384→0xEDED0]
- `OpenGLHwInfo/Darwin24/0x1636`：原生 [332→0xEDEE0, 407→0xEDED0, 468→0xEDED0]；已修复 [360→0xEDEE0, 384→0xEDED0]
- `OpenGLHwInfo/Darwin24/0x1638`：原生 [332→0xEDEE0, 407→0xEDED0, 468→0xEDED0]；已修复 [360→0xEDEE0, 384→0xEDED0]
- `OpenGLHwInfo/Darwin24/0x164C`：原生 [332→0xEDEE0, 407→0xEDED0, 468→0xEDED0]；已修复 [360→0xEDEE0, 384→0xEDED0]
- `OpenGLHwInfo/Darwin25/0x15D8`：原生 [332→0xED420, 407→0xED410, 468→0xED410]；已修复 [360→0xED420, 384→0xED410]
- `OpenGLHwInfo/Darwin25/0x15DD`：原生 [332→0xED420, 407→0xED410, 468→0xED410]；已修复 [360→0xED420, 384→0xED410]
- `OpenGLHwInfo/Darwin25/0x15E7`：原生 [332→0xED420, 407→0xED410, 468→0xED410]；已修复 [360→0xED420, 384→0xED410]
- `OpenGLHwInfo/Darwin25/0x1636`：原生 [332→0xED420, 407→0xED410, 468→0xED410]；已修复 [360→0xED420, 384→0xED410]
- `OpenGLHwInfo/Darwin25/0x1638`：原生 [332→0xED420, 407→0xED410, 468→0xED410]；已修复 [360→0xED420, 384→0xED410]
- `OpenGLHwInfo/Darwin25/0x164C`：原生 [332→0xED420, 407→0xED410, 468→0xED410]；已修复 [360→0xED420, 384→0xED410]

## 7. 实机验证边界

- 当前版本尚未完成实机启动和图形工作负载验收。

## 8. 新旧计划对照基座

- 共享缓存：`tools/vpf/plan_probe.cpp` + `tools/vpf/compare_plan.py` +
  `tools/vpf/fixtures/baseline.json`。
- OpenGL 页计划：`tools/dvpf/display_plan_probe.cpp` + `tools/dvpf/compare_display_plan.py`。
- 清单与生成头：`python3 tools/dvpf/generate_display_manifest.py --check`。
- 逐项等价：`python3 tools/test_display_plan_equivalence.py`；字节、地址、函数引用和状态必须一致。

## 9. 验证命令

```sh
python3 tools/build_opengl_patch.py --check
python3 tools/vpf/generate_manifest.py --check
python3 tools/vpf/validate_manifest.py
python3 tools/dvpf/generate_display_manifest.py --check
python3 tools/test_display_baseline.py
python3 tools/test_display_manifest.py
python3 tools/test_display_plan_equivalence.py
python3 tools/test_display_capability_state.py
python3 tools/test_display_cross_module_gate.py
python3 tools/test_display_transaction_executor.py
python3 tools/test_vpf_gl_page_adapter.py
python3 tools/test_vpf_gl_dynamic_variants.py
python3 tools/test_vpf_gl_mounted_evidence.py
python3 tools/test_kernel_display_evidence.py
python3 tools/test_vpf_display_semantic_variants.py
python3 tools/vpf/build_gl_evidence.py --fixtures --check
python3 tools/vpf/analyze_display_variants.py --fail-on-rejected
python3 tools/test_vpf_manifest.py
python3 tools/test_vpf_plan.py
python3 tools/test_vpf_baseline.py
python3 tools/test_vpf_feature_state.py
python3 tools/test_vpf_lifecycle.py
```
