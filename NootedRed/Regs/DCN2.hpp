// DCN2 Register Offsets
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <Regs/DCNRegisterLayout.hpp>

inline constexpr DCNRegisterLayout DCN2Registers{
    .hubpStride = 0xDC,
    .otgStride  = 0x80,
    .offsets = {
        .hubpretControl                  = 0x66C,
        .hubpSurfaceConfig               = 0x5E5,
        .hubpAddrConfig                  = 0x5E6,
        .hubpTilingConfig                = 0x5E7,
        .hubpPriViewportStart            = 0x5E9,
        .hubpPriViewportDimension        = 0x5EA,
        .hubpreqSurfacePitch             = 0x607,
        .hubpreqPrimarySurfaceAddress    = 0x60A,
        .hubpreqPrimarySurfaceAddressHigh = 0x60B,
        .hubpreqFlipControl              = 0x61B,
        .hubpreqSurfaceEarliestInuse     = 0x625,
        .hubpreqSurfaceEarliestInuseHigh = 0x626,
        .otgControl                      = 0x1B41,
        .otgInterlaceControl             = 0x1B44,
    },
};
