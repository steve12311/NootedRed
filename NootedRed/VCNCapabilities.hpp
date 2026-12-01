// Vega 核显的视频能力；VCN1 不能复用当前 VCN2 引擎接入。
#pragma once
#include <ASICProfile.hpp>
#include <PenguinWizardry/KernelVersion.hpp>

namespace VCNCapabilities
{

    using Generation = ASICProfile::VideoIP;
    using Capability = ASICProfile::Hardware;

    inline constexpr const Capability* findDevice(UInt32 deviceID) { return ASICProfile::find(deviceID); }

    // 3=未知设备，4=未适配的系统，5=未实现的视频代际；0 才允许进入驱动 ABI 核验。
    inline constexpr UInt32 rejection(const Capability* capability, const PenguinWizardry::KernelVersion& version)
    {
        if (!capability) { return 3; }
        if (capability->video != Generation::VCN22) { return 5; }
        if (!version.majorMatches(MACOS_14) && !version.majorMatches(MACOS_15) && !version.majorMatches(MACOS_26)) {
            return 4;
        }
        return 0;
    }

    inline constexpr UInt32 rejection(UInt32 deviceID, const PenguinWizardry::KernelVersion& version)
    {
        return rejection(findDevice(deviceID), version);
    }

}    // namespace VCNCapabilities
