#pragma once

#include <GPUDriversAMD/RavenIPOffset.hpp>
#include <IOKit/IOTypes.h>

struct DCNRegisterLayout
{
    struct Offsets
    {
        bool   isValid;
        UInt32 hubpretControl;
        UInt32 hubpSurfaceConfig;
        UInt32 hubpAddrConfig;
        UInt32 hubpTilingConfig;
        UInt32 hubpPriViewportStart;
        UInt32 hubpPriViewportDimension;
        UInt32 hubpreqSurfacePitch;
        UInt32 hubpreqPrimarySurfaceAddress;
        UInt32 hubpreqPrimarySurfaceAddressHigh;
        UInt32 hubpreqFlipControl;
        UInt32 hubpreqSurfaceEarliestInuse;
        UInt32 hubpreqSurfaceEarliestInuseHigh;
        UInt32 otgControl;
        UInt32 otgInterlaceControl;
    };

    struct ShiftsMasks
    {
        bool   isValid;
        UInt32 viewportYStartMask;
        UInt8  viewportYStartShift;
        UInt32 viewportHeightMask;
        UInt8  viewportHeightShift;
        UInt32 primarySurfaceHi;
        UInt32 otgEnable;
        UInt32 otgInterlaceEnable;
    };

    UInt32 hubpStride;
    UInt32 otgStride;
    Offsets offsets;

    static inline constexpr ShiftsMasks masks{true, 0x3FFF0000, 16, 0x3FFF0000, 16, 0xFFFF, 1, 1};

    constexpr Offsets forPipe(UInt32 pipe) const
    {
        const UInt32 hubp = DCN_BASE_2 + hubpStride * pipe;
        const UInt32 otg  = DCN_BASE_2 + otgStride * pipe;
        return {
            .isValid = true,
            .hubpretControl                  = hubp + offsets.hubpretControl,
            .hubpSurfaceConfig               = hubp + offsets.hubpSurfaceConfig,
            .hubpAddrConfig                  = hubp + offsets.hubpAddrConfig,
            .hubpTilingConfig                = hubp + offsets.hubpTilingConfig,
            .hubpPriViewportStart            = hubp + offsets.hubpPriViewportStart,
            .hubpPriViewportDimension        = hubp + offsets.hubpPriViewportDimension,
            .hubpreqSurfacePitch             = hubp + offsets.hubpreqSurfacePitch,
            .hubpreqPrimarySurfaceAddress    = hubp + offsets.hubpreqPrimarySurfaceAddress,
            .hubpreqPrimarySurfaceAddressHigh = hubp + offsets.hubpreqPrimarySurfaceAddressHigh,
            .hubpreqFlipControl              = hubp + offsets.hubpreqFlipControl,
            .hubpreqSurfaceEarliestInuse     = hubp + offsets.hubpreqSurfaceEarliestInuse,
            .hubpreqSurfaceEarliestInuseHigh = hubp + offsets.hubpreqSurfaceEarliestInuseHigh,
            .otgControl                      = otg + offsets.otgControl,
            .otgInterlaceControl             = otg + offsets.otgInterlaceControl,
        };
    }
};
