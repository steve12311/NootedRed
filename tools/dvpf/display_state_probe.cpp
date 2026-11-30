// DVPF 状态探针：显示组依赖、拒绝原因和共享账本视图。
#include <VPF/DisplayCapabilityState.hpp>
#include <VPF/DisplayDependencyPlanner.hpp>
#include <VPF/DisplayRuntime.hpp>
#include <cstdio>
#include <cstdlib>

using namespace VPF;

static unsigned failures = 0;

static void check(const bool condition, const char* label)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", label);
        ++failures;
    }
}

static DisplayPlannerInput input(const UInt32 os, const UInt32 device, const UInt32 groups, const UInt32 external,
                                 const UInt32 verified = allFeatureBits, const bool experimental = false)
{
    return DisplayPlannerInput{os, device, groups, verified, external, experimental};
}

static void expectReason(const DisplayGroupResult& result, const DisplayGroup group, const DisplayRejectReason reason,
                         const char* label)
{
    check(result.reasons[static_cast<UInt32>(group)] == reason, label);
}

static void testPlanner()
{
    constexpr UInt32 allGroups = allDisplayGroupBits;
    check(requestedGroupsForDisplayFix(false, 25) == 0, "policy disabled");
    check((requestedGroupsForDisplayFix(true, 25) & allGroups) == allGroups, "policy darwin25");
    check((requestedGroupsForDisplayFix(true, 23) & displayGroupBit(DisplayGroup::MetalRenderCore)) != 0,
          "policy darwin23 render");
    check((requestedGroupsForDisplayFix(true, 25) & ~allDisplayGroupBits) == 0, "policy group bits");
    constexpr UInt32 displayExternal =
        ExternalOpenGLPageHook | ExternalMetalBridge | ExternalKernelDisplay;

    // 越界组位不对应任何组，必须被忽略，不能启用或报告为某个现有组。
    const auto darwin25 = planDisplay(input(OsDarwin25, 0x1638, allGroups | ~allDisplayGroupBits, displayExternal));
    check(!darwin25.cycle, "darwin25 cycle");
    check(darwin25.enabled == allGroups && darwin25.rejected == 0, "darwin25 enabled");
    const auto invalidOnly = planDisplay(input(OsDarwin25, 0x1638, ~allDisplayGroupBits, displayExternal));
    check(invalidOnly.enabled == 0 && invalidOnly.rejected == 0 && invalidOnly.orderCount == 0, "invalid group bits");

    const auto darwin24 = planDisplay(input(OsDarwin24, 0x1638, allGroups, displayExternal));
    check((darwin24.enabled & allGroups) == allGroups, "darwin24 enabled");
    check((darwin24.rejected & allGroups) == 0, "darwin24 rejected");

    const auto darwin23 = planDisplay(input(OsDarwin23, 0x1638, allGroups, displayExternal));
    check(darwin23.enabled == allGroups && darwin23.rejected == 0, "darwin23 all groups");

    const auto noMetal =
        planDisplay(input(OsDarwin25, 0x1638, allGroups, ExternalOpenGLPageHook | ExternalKernelDisplay));
    check((noMetal.enabled & displayGroupBit(DisplayGroup::MetalRenderCore)) == 0, "no metal enabled");
    expectReason(noMetal, DisplayGroup::MetalRenderCore, DisplayRejectReason::MissingExternalPrerequisite,
                 "no metal reason");
    check((noMetal.enabled & displayGroupBit(DisplayGroup::GLHwInfo)) != 0, "no metal gl");
    constexpr auto topology = displayGroupBit(DisplayGroup::MetalTopology);
    constexpr auto render = displayGroupBit(DisplayGroup::MetalRenderCore);
    constexpr auto topologyEvidence = featureBit(FeatureId::DisplayMetalTopology);
    constexpr auto renderEvidence = featureBit(FeatureId::DisplaySRD);
    expectReason(noMetal, DisplayGroup::MetalTopology, DisplayRejectReason::MissingExternalPrerequisite,
                 "topology requires Metal bridge");
    const auto topologyOnly = planDisplay(input(OsDarwin25, 0x1638, MetalDisplayGroups, ExternalMetalBridge,
                                                topologyEvidence));
    const auto renderOnly = planDisplay(input(OsDarwin25, 0x1638, MetalDisplayGroups, ExternalMetalBridge,
                                              renderEvidence));
    check(topologyOnly.enabled == topology && topologyOnly.rejected == render, "topology independent of SRD");
    check(renderOnly.enabled == render && renderOnly.rejected == topology, "SRD independent of topology");
    expectReason(renderOnly, DisplayGroup::MetalTopology, DisplayRejectReason::MissingEvidence,
                 "topology requires its own evidence");

    // 不可安装组默认拒绝；仅显式实验模式才进入规划。
    constexpr DisplayGroupSpec experimental[] = {
        {DisplayGroup::GLHwInfo, "A", featureBit(FeatureId::DisplayOpenGLHwInfo), 0, 0, false},
    };
    const auto locked = evaluateDisplayGroups(
        input(OsDarwin25, 0x1638, displayGroupBit(DisplayGroup::GLHwInfo), displayExternal), experimental, 1);
    check(locked.enabled == 0 && (locked.rejected & displayGroupBit(DisplayGroup::GLHwInfo)) != 0,
          "experimental rejected");
    expectReason(locked, DisplayGroup::GLHwInfo, DisplayRejectReason::ExperimentalDisabled, "experimental reason");
    const auto unlocked = evaluateDisplayGroups(
        input(OsDarwin25, 0x1638, displayGroupBit(DisplayGroup::GLHwInfo), displayExternal, allFeatureBits, true),
        experimental, 1);
    check((unlocked.enabled & displayGroupBit(DisplayGroup::GLHwInfo)) != 0, "experimental enabled");
    // 组表长度超过组数或为空必须失败闭合。
    check(evaluateDisplayGroups(input(OsDarwin25, 0x1638, allGroups, displayExternal), DefaultDisplayGroups,
                                DisplayGroupCount + 1)
              .cycle,
          "group table overflow");
    check(evaluateDisplayGroups(input(OsDarwin25, 0x1638, allGroups, displayExternal), nullptr, 0).cycle,
          "group table empty");

    // 组级环必须失败闭合，不允许部分成功。
    constexpr DisplayGroupSpec cyclic[] = {
        {DisplayGroup::GLHwInfo, "A", featureBit(FeatureId::DisplayOpenGLHwInfo),
         displayGroupBit(DisplayGroup::KernelGFX9), 0, true},
        {DisplayGroup::KernelGFX9, "B", featureBit(FeatureId::KernelGFX9Capabilities),
         displayGroupBit(DisplayGroup::GLHwInfo), 0, true},
    };
    const auto cycle = evaluateDisplayGroups(
        input(OsDarwin25, 0x1638, displayGroupBit(DisplayGroup::GLHwInfo), displayExternal), cyclic, 2);
    check(cycle.cycle && cycle.enabled == 0, "group cycle");

    constexpr DisplayGroupSpec missingDependency[] = {
        {DisplayGroup::GLHwInfo, "A", featureBit(FeatureId::DisplayOpenGLHwInfo),
         displayGroupBit(DisplayGroup::KernelGFX9), 0, true},
    };
    const auto missing = evaluateDisplayGroups(
        input(OsDarwin25, 0x1638, displayGroupBit(DisplayGroup::GLHwInfo), displayExternal), missingDependency, 1);
    check((missing.rejected & displayGroupBit(DisplayGroup::GLHwInfo)) != 0, "missing group dependency");
    expectReason(missing, DisplayGroup::GLHwInfo, DisplayRejectReason::MissingDependency, "missing group reason");

    // 组级冲突：loser 被拒绝，winner 保留。
    constexpr DisplayGroupConflict conflict[] = {{DisplayGroup::KernelGFX9, DisplayGroup::GLHwInfo}};
    const auto                     conflicted = evaluateDisplayGroups(
        input(OsDarwin25, 0x1638, displayGroupBit(DisplayGroup::GLHwInfo) | displayGroupBit(DisplayGroup::KernelGFX9),
                                  displayExternal),
        DefaultDisplayGroups, DisplayGroupCount, conflict, 1);
    check((conflicted.enabled & displayGroupBit(DisplayGroup::GLHwInfo)) != 0, "conflict winner");
    check((conflicted.rejected & displayGroupBit(DisplayGroup::KernelGFX9)) != 0, "conflict loser");
    expectReason(conflicted, DisplayGroup::KernelGFX9, DisplayRejectReason::GroupConflict, "conflict reason");
}

static void testLedger()
{
    CapabilityLedger ledger;
    constexpr UInt64 map   = 0x1000;
    constexpr auto   group = DisplayGroup::GLHwInfo;
    check(displayGroupState(ledger, map, group) == DisplayGroupState::Disabled, "ledger disabled");
    check(markDisplayGroup(ledger, map, group, CapabilityState::Eligible), "ledger eligible");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::Candidate, "ledger candidate");
    check(markDisplayGroup(ledger, map, group, CapabilityState::ImageResolved), "ledger resolved");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::Resolved, "ledger resolved state");
    check(markDisplayGroup(ledger, map, group, CapabilityState::Verified), "ledger verified");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::Verified, "ledger verified state");
    check(markDisplayGroup(ledger, map, group, CapabilityState::Prepared), "ledger prepared");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::InstallEligible, "ledger eligible install");
    check(markDisplayGroup(ledger, map, group, CapabilityState::Installing), "ledger installing");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::Installing, "ledger installing state");
    check(markDisplayGroup(ledger, map, group, CapabilityState::Installed), "ledger installed");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::Installed, "ledger installed state");
    check(markDisplayGroup(ledger, map, group, CapabilityState::RuntimeObserved), "ledger observed");
    check(displayGroupState(ledger, map, group) == DisplayGroupState::RuntimeObserved, "ledger observed state");

    constexpr UInt64 rejectedMap = 0x2000;
    check(markDisplayGroup(ledger, rejectedMap, group, CapabilityState::Unsupported), "ledger unsupported");
    check(displayGroupState(ledger, rejectedMap, group) == DisplayGroupState::Unsupported, "ledger unsupported state");

    constexpr UInt64 rejected = 0x3000;
    check(markDisplayGroup(ledger, rejected, group, CapabilityState::Rejected), "ledger rejected");
    check(displayGroupState(ledger, rejected, group) == DisplayGroupState::Rejected, "ledger rejected state");

    constexpr UInt64 rollback = 0x4000;
    constexpr auto   render   = DisplayGroup::MetalRenderCore;
    check(markDisplayGroup(ledger, rollback, render, CapabilityState::Eligible), "ledger rollback eligible");
    check(markDisplayGroup(ledger, rollback, render, CapabilityState::ImageResolved), "ledger rollback resolved");
    check(markDisplayGroup(ledger, rollback, render, CapabilityState::Verified), "ledger rollback verified");
    check(markDisplayGroup(ledger, rollback, render, CapabilityState::Prepared), "ledger rollback prepared");
    check(markDisplayGroup(ledger, rollback, render, CapabilityState::Installing), "ledger rollback installing");
    // 一个功能组回滚失败必须让整个组失败闭合。
    check(ledger.set(rollback, FeatureId::DisplaySRD, CapabilityState::RollbackFailed), "ledger rollback fail");
    check(displayGroupState(ledger, rollback, render) == DisplayGroupState::RollbackFailed, "ledger rollback state");
    check(ledger.set(rollback, FeatureId::DisplaySRD, CapabilityState::Quarantined), "ledger quarantine");
    check(displayGroupState(ledger, rollback, render) == DisplayGroupState::Quarantined, "ledger quarantine state");
    check(!ledger.set(rollback, FeatureId::DisplaySRD, CapabilityState::Eligible), "ledger no retry");
}

static void testRuntime()
{
    DisplayRuntime runtime;
    for (UInt32 major = 23; major <= 25; ++major) {
        const auto groups = requestedGroupsForDisplayFix(true, major) & MetalDisplayGroups;
        runtime.reset(0x1000, major, 0x1638, groups);
        check(!runtime.begin() && !runtime.ready(), "runtime no evidence no write");
        const auto features = runtime.features();
        check(!runtime.verify(0, ExternalMetalBridge), "runtime missing evidence");
        check(runtime.verify(features, 0), "runtime complete evidence");
        check(runtime.begin() && runtime.ready(), "runtime eligible allows write");
        check(runtime.installed(features), "runtime all delivered");
        check(runtime.state(DisplayGroup::MetalRenderCore) == DisplayGroupState::Installed, "render installed");
        check(runtime.state(DisplayGroup::MetalTopology) == DisplayGroupState::Installed, "topology installed");
    }
    runtime.reset(0x2000, 25, 0x1638, MetalDisplayGroups);
    check(runtime.verify(runtime.features(), ExternalMetalBridge) && runtime.begin(), "runtime resolve evidence");
    runtime.failed(false);
    check(!runtime.ready(), "runtime quarantine prevents continuation");
    check(runtime.state(DisplayGroup::MetalRenderCore) == DisplayGroupState::Quarantined,
          "runtime rollback failure quarantines render");
    check(!runtime.installed(runtime.features()), "runtime cannot promote failed install");

    constexpr auto topology = DisplayGroup::MetalTopology;
    constexpr auto topologyGroup = displayGroupBit(topology);
    constexpr auto topologyFeature = featureBit(FeatureId::DisplayMetalTopology);
    runtime.reset(0x2100, 25, 0x1638, topologyGroup);
    check(!runtime.verify(featureBit(FeatureId::DisplaySRD), ExternalMetalBridge) && !runtime.begin(),
          "SRD evidence cannot install topology");
    check(runtime.state(topology) == DisplayGroupState::Rejected, "topology missing evidence state");
    check(runtime.verify(topologyFeature, 0) && runtime.begin(), "topology eligible with its own evidence");
    runtime.failed(true);
    check(runtime.state(topology) == DisplayGroupState::RollbackComplete
              && runtime.state(DisplayGroup::MetalRenderCore) == DisplayGroupState::Disabled,
          "topology rollback only affects topology");
    runtime.reset(0x2100, 25, 0xFFFF, topologyGroup);
    check(!runtime.verify(topologyFeature, ExternalMetalBridge)
              && runtime.state(topology) == DisplayGroupState::Unsupported, "topology unsupported device");
    runtime.reset(0x2100, 26, 0x1638, topologyGroup);
    check(!runtime.verify(topologyFeature, ExternalMetalBridge), "topology unsupported OS");

    const auto gl = displayGroupBit(DisplayGroup::GLHwInfo);
    runtime.reset(0x3000, 25, 0x1638, gl);
    check(!runtime.ready(), "runtime new page cannot reuse prior state");
    check(!runtime.verify(runtime.features(), 0) && !runtime.begin(), "runtime missing page hook");
    check(runtime.verify(0, ExternalOpenGLPageHook) && runtime.begin(), "runtime page ready");
    runtime.failed(true);
    check(runtime.state(DisplayGroup::GLHwInfo) == DisplayGroupState::RollbackComplete && !runtime.ready(),
          "runtime recovered failure cannot continue");
    runtime.reset(0x4000, 25, 0xFFFF, gl);
    check(!runtime.verify(allFeatureBits, ExternalOpenGLPageHook) && !runtime.begin(), "runtime unsupported device");
    runtime.reset(0x5000, 26, 0x1638, gl);
    check(!runtime.verify(allFeatureBits, ExternalOpenGLPageHook) && !runtime.begin(), "runtime unsupported OS");
    runtime.reset(0x6000, 25, 0x1638, 0);
    check(!runtime.verify(allFeatureBits, ExternalOpenGLPageHook) && !runtime.begin(), "runtime disabled policy");
    runtime.reset(0, 25, 0x1638, gl);
    check(runtime.verify(allFeatureBits, ExternalOpenGLPageHook) && !runtime.begin(), "runtime missing address space");
}

int main()
{
    testPlanner();
    testLedger();
    testRuntime();
    if (failures) {
        std::fprintf(stderr, "FAILED: %u checks\n", failures);
        return 1;
    }
    std::printf("PASS DVPF display state probe\n");
    return 0;
}
