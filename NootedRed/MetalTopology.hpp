#pragma once
#include <MetalTopologyOriginal.inc>
#include <VPF/FastResolution.hpp>
#include <VPF/VerifiedPatchPlan.hpp>
#include <sys/proc.h>

namespace MetalTopology
{
    constexpr UInt32 TailSize = MetalTopologyData::TailSize;
    struct Plan
    {
        UInt8 original[TailSize]{}, replacement[TailSize]{};
    };

    bool prepare(UInt16 device);
    bool resolve(UserSharedCache::Input& input, UInt64 base, VPF::FastResolution& fast,
                 const VPF::FeatureManifest& manifest, Plan& plan, VPF::VerifiedPatchPlan& verified);
    void report(proc_t process);
}
