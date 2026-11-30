#pragma once
#include <UserSurfaceSyncData.hpp>
#include <VPF/FastResolution.hpp>
#include <sys/proc.h>

namespace MetalTopology
{
    constexpr UInt32 TailSize = 0x228 - 0x10f;
    struct Plan
    {
        UserSurfaceSyncData::Patch patch{};
        UInt8 original[TailSize]{}, replacement[TailSize]{};
    };

    bool prepare();
    bool resolve(UserSharedCache::Input& input, UInt64 base, VPF::FastResolution& fast, Plan& plan);
    void report(proc_t process);
}
