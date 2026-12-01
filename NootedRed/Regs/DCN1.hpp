// DCN1 Register Offsets
//
// Copyright © 2024-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <Regs/DCNRegisterLayout.hpp>

inline constexpr DCNRegisterLayout DCN1Registers{
    .hubpStride = 0xC4,
    .otgStride  = 0x80,
    .offsets = {
        .hubpretControl                  = 0x5E0,
        .hubpSurfaceConfig               = 0x559,
        .hubpAddrConfig                  = 0x55A,
        .hubpTilingConfig                = 0x55B,
        .hubpPriViewportStart            = 0x55C,
        .hubpPriViewportDimension        = 0x55D,
        .hubpreqSurfacePitch             = 0x57B,
        .hubpreqPrimarySurfaceAddress    = 0x57D,
        .hubpreqPrimarySurfaceAddressHigh = 0x57E,
        .hubpreqFlipControl              = 0x58E,
        .hubpreqSurfaceEarliestInuse     = 0x597,
        .hubpreqSurfaceEarliestInuseHigh = 0x598,
        .otgControl                      = 0x1B41,
        .otgInterlaceControl             = 0x1B44,
    },
};
