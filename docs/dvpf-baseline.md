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
| `NootedRed/AMDGFX9DCN1Display.cpp` | `a71d5ac09602218d105aac232720df3680e35774f08db5cf6a2affa9a6fa2253` |
| `NootedRed/AMDGFX9DCN2Display.cpp` | `776c8bc531f14f3303cd627d6bb5174ef2fa5d0f0437f3cb6a8af3a8d6677fb8` |
| `NootedRed/AMDGFX9DCNDisplay.cpp` | `20532c9801ac35c64cb56264bf9d43db579bbf63058edc576ad9220d99662635` |
| `NootedRed/AMDGFX9DCNDisplay.hpp` | `cd3a10650c0b4e8f96e68909d0b2a7fe38a6c44a983912823dffcfaf8bac0cb7` |
| `NootedRed/ASICCaps.hpp` | `b0db135859d894936536039dcd854748679e394fffae12137dffb9b4e66c0737` |
| `NootedRed/ASICProfile.hpp` | `dca3a2af90aabd9ac590e3220460b0e088393f37bced887d0c5fe67efddcbc39` |
| `NootedRed/DisplayEDID.cpp` | `3f54f100ad3122119b6f040c2c991d16efee20b21119c501087379b596bb747f` |
| `NootedRed/DisplayEDID.hpp` | `102e2df6e3c4c0ebb46a4792bca8e6aece6aceb4b38aa2049698e8e647f1f2d1` |
| `NootedRed/FramebufferCaps.hpp` | `a80333f46ceec6b3d2099faa293f4ad14e9d1c4392acac52727283c6c9286b75` |
| `NootedRed/GFX9Topology.hpp` | `b01a5a998b5b83f32820b9232a389c8e959aa30ef4db30183117ddca0bb660d3` |
| `NootedRed/GPUContext.hpp` | `ee90725c9b7341f5762e7254cea5459acf580d70112b2cb97e7e303419e2c6fc` |
| `NootedRed/HDMIWake.hpp` | `31b38acc3ab885e29f77d1fef591c9843f30b89566d68e3d7321ed52ca54345d` |
| `NootedRed/HWLibs.cpp` | `4a42d21871827993219c55415359f2d6a4e6c69c1a08a71f8748f8f3412c89f4` |
| `NootedRed/HWLibs.hpp` | `b17e7719789d5f9b1b99d9ad4649cc5a290c2c26060f42611b08af29322119e6` |
| `NootedRed/KernelDisplayEvidence.cpp` | `cfb1861b6ecf5d05363910c7e5157b0c977e29c784c1d364fb35675474589cea` |
| `NootedRed/KernelDisplayEvidence.hpp` | `ccc2b6c1e0f006073bfe58909f088dd74a9c1e21e689be0561f389ac19591895` |
| `NootedRed/MetalTopology.cpp` | `d51267aa24a820ad39450a7ad854743602a457e389a986e8f7199c1f2010ba67` |
| `NootedRed/MetalTopologyOriginal.inc` | `d9aaab38fb9f1b9842205eb8033825c28158b36508a2cb2c19da574d2692c5b3` |
| `NootedRed/MetalTopologyPayload.s` | `7a6a9eb19b14e6bd4418b1fc61dd40de857f602ed8df10e231fd62b124ece909` |
| `NootedRed/NRed.cpp` | `f078a02e3f988b25a9488991e6f18824d76626b773dfe97a3e9bc4d7852e3182` |
| `NootedRed/Regs/DCN1.hpp` | `73846cec2ad0905d47f882785358670190b96de366b725bc3c7e6644d4eed8ad` |
| `NootedRed/Regs/DCN2.hpp` | `9ca4097dd25427673f854f045f14e9cf41c8e526df3d8580df987fa94c5b14e5` |
| `NootedRed/Regs/DCNRegisterLayout.hpp` | `bd90e856fa611d08e53a8aa4ef02f05cd96bcd1351f82e5b7355f8409feddbcb` |
| `NootedRed/UserCacheResolver.hpp` | `e941b09e870edf61ab7b058808932a62b8697735e46e7a240671394a9d3a61d0` |
| `NootedRed/UserOpenGL.cpp` | `7777b2f1c67920fd4051a542a8bb9ff18d559e37e8e91f3c2fd621ea58f82d66` |
| `NootedRed/UserOpenGLData.hpp` | `1fa6d8f8517ccfd3785ba30acd7baf7a80b46c9f32b3f63f90b4feb6d4114b9b` |
| `NootedRed/UserOpenGLResolver.hpp` | `ce9985d4711ad9e36e50f39c8287e1162a0caf60cad614d6ce486d33124ddb5d` |
| `NootedRed/UserPatchCoordinator.cpp` | `6eae966b9c1ebcee4f47bda38d96ee30c39ee4a1e914f0ee93ec6f8b8970d4b0` |
| `NootedRed/UserPatchCoordinator.hpp` | `d260050c545cd5a7444c9e5384b2e6006a3d6360b7c583d837625ded4523892f` |
| `NootedRed/UserPatchMapGate.hpp` | `6d0b86ad16a7453f85f4e03a087eeb6e7ee6c557deaa51648a951e492f8144c0` |
| `NootedRed/UserPatchMemory.hpp` | `aed903b82c278a2a5eeac726f9eb39cda2877f8d74d1574cabf291e42571335b` |
| `NootedRed/UserPatchProfiles.hpp` | `62007d07f400cddb8b5791de7d1cb4f4dda3fb77d82006a5f72f0af45dc00450` |
| `NootedRed/UserSequoiaSurfaceData.hpp` | `1104b7debc95509a1324f36605915fccb96a84e04f1d6cfe106d32e80cd8869b` |
| `NootedRed/UserSharedCache.hpp` | `b70f6bcf15a994ca010ef7c11bd667b0a2abed158c7672a00c6fb8964ec39aac` |
| `NootedRed/UserSonomaSurfaceData.hpp` | `ddfec585505093cb207c29344ca88b1f17328a2ecc542d54da1294f8c5545f64` |
| `NootedRed/UserSurfaceSync.cpp` | `67427021baf54b8b4cac332dbe9d0cb3124133e8d14f879c8cef266d87442ea6` |
| `NootedRed/UserSurfaceSyncData.hpp` | `57ddd67f7717e85229d91c7ded68b30f5c5787d9caf5be4fcae6116ba0af47ef` |
| `NootedRed/UserSurfaceSyncResolver.hpp` | `70a32ecd1a9dc233f054f8d6760fceb91c9d3e29e7537dcc1c9225aac07c455e` |
| `NootedRed/UserVideoDecode.cpp` | `19717c5dec77a7ccd5c64809af8a060ab4de0e87ff52b9f67fc591a02079721b` |
| `NootedRed/VCNCapabilities.hpp` | `06157467e237356b7bfed293eb6d87b94947b50f3edada870fedc33e47e4b61d` |
| `NootedRed/VPF/DisplayDependencyPlanner.hpp` | `6561a41b694dd146cb9226b6be51664473aac34bd8decf2aa7b41a0daff3623b` |
| `NootedRed/VPF/DisplayManifest.hpp` | `97aa8caa3e9e7f4c9c289f4d6bfe273b8b211448b01046cae8cc7af9727debfb` |
| `NootedRed/VPF/DisplayManifestData.hpp` | `fe9db7b60280528a9c2954f6a316e235791ad9a3e298d99661d6a3518b7dcfbb` |
| `NootedRed/VPF/DisplayPlan.hpp` | `5c5132b166c25cf0a2d48d86fd0c9a284359999e66de0e8763f241a5c518b35a` |
| `NootedRed/VPF/DisplayPlanAdapters.hpp` | `eb5c60c3e76f981e60ee37eadbba0eb407fd2e331753a6b7c0fb8049db1297cc` |
| `NootedRed/VPF/DisplayRuntime.hpp` | `94c60fc947880fd587bd42ff1be12bdd167bcfd333f071fd8438dec269827be4` |
| `NootedRed/VPF/GLManifestData.hpp` | `c4f735ea1d026a563146363b7d680f4095894847c4865760d779100d9e515bb5` |
| `NootedRed/VPF/MetalTransactionExecutor.hpp` | `db17db74348da5cf6603d2807fc11c7f9d88f307e4cd344b954cbc190e8936ca` |
| `NootedRed/VPF/PatchManifestData.hpp` | `88614ea51853323d1c3a63842b4aefd051388f7c11cdcd4ae13947f2b7106b47` |
| `NootedRed/VPF/ResolutionIdentity.hpp` | `67e74793c58ce3701219318fd3e3e621ca76f2c3529e376960e1af4f74de872b` |
| `NootedRed/VPF/ValidatedPageBackend.hpp` | `4d1d1e6f2a348cd49aa7654de94462eb867abd1dc61a6a2edbc55d5c563befcd` |
| `NootedRed/VPF/VerifiedPatchPlan.hpp` | `f21f84aff90a12f02c0af3157dafde7a9956f51af30d58a916a435bd62b5d7d4` |
| `NootedRed/X5000.cpp` | `dad40ddcca3c3b725a9aa798a48b6e0429bf044744f0e02b32ac9e9649c3eb43` |
| `NootedRed/X6000FB.cpp` | `fe2ac85e4ae5df92301d4b53f3592f804c61ec3b58124bdbb96bb4bf61315f8a` |
| `tools/build_cache_section_targets.py` | `a2fdccda1d2597411b4b2df3d86466e6520ecb4290e4be7053aeb2578439dc59` |
| `tools/build_opengl_patch.py` | `592925d8aeeb594bae28e8d22a15f232b581e63fc06b64d9e88ce77e57a3e652` |
| `tools/build_sequoia_surface.py` | `1f1e1c7cc3fc749656e74284e84df90199eb8f93e193137d913934a99567f137` |
| `tools/build_surface_sync_patch.py` | `d4182babbec51d716838ed2b8490c46738ed019fc8f88c27a89055be5ed64318` |
| `tools/display_devices.py` | `3ae3b33ca592e265e6eecdb64b38121dad0472bd890ca9f617d2bd04bc13a70a` |
| `tools/dvpf/gl_page_adapter_probe.cpp` | `78e70146a314b17bd64f10855db72a3c64253e170421da7882d19cfe8aa01c15` |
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
| `tools/vpf/gl_dynamic_variants_probe.cpp` | `0a9928a7364122975b66fe5656b29dcf9dc6fe380a1ad82b6434e2649b0f89c7` |
| `tools/vpf/gl_evidence.py` | `3f374b5261ab5b26a17ae44b1a37e888c8cf3eac2ab70d4d80f18a8b39ef300b` |

## 3. 启动参数与诊断属性

- 启用：`-NRedDisplayFix`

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
- `NRedMMHubReadbackFix`
- `NRedMetalTopologyApplied`
- `NRedMetalTopologyEnabled`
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
- `NRedSrdSharedDynamicApplied`
- `NRedSrdSharedDynamicMatched`
- `NRedSrdSharedDynamicReads`
- `NRedSrdSharedDynamicRejected`
- `NRedSrdSharedEnabled`
- `NRedSrdSharedLastError`
- `NRedSrdSharedRejectSkips`
- `NRedSrdSharedRejected`
- `NRedSrdSharedRequested`
- `NRedSrdSharedWindowServerApplied`
- `NRedSrdSharedWindowServerPID`
- `NRedUMAMetalApplied`

## 4. 设备白名单

APU 设备来自 `ASICProfile.hpp`。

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
python3 tools/test_hardware_profiles.py
python3 tools/test_vpf_display_semantic_variants.py
python3 tools/vpf/build_gl_evidence.py --fixtures --check
python3 tools/vpf/analyze_display_variants.py --fail-on-rejected
python3 tools/test_vpf_manifest.py
python3 tools/test_vpf_plan.py
python3 tools/test_vpf_baseline.py
python3 tools/test_vpf_feature_state.py
python3 tools/test_vpf_lifecycle.py
```
