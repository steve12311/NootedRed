#pragma once

#include <IOKit/IOTypes.h>

namespace ASICProfile
{
    enum class Family { Raven, Picasso, Renoir, GreenSardine };
    enum class GraphicsIP { GC91, GC92, GC93 };
    enum class DisplayIP { DCN1, DCN2 };
    enum class VideoIP : UInt32 { VCN1 = 0x0100, VCN22 = 0x0202 };
    enum class SecurityProcessor { PSP10, PSP12 };

    struct Revision
    {
        GraphicsIP graphics;
        UInt16 enumerated;
        bool renoirE{false};

        constexpr UInt32 maxComputeUnits() const
        {
            return graphics == GraphicsIP::GC93 ? 8 : graphics == GraphicsIP::GC92 ? 3 : 11;
        }
    };

    struct Hardware
    {
        UInt16 deviceID;
        Family family;
        VideoIP video;
        UInt32 vaFamily;
        DisplayIP display;
        SecurityProcessor psp;
        GraphicsIP graphics;
        UInt16 enumRevision;

        constexpr Revision initialRevision() const { return {graphics, enumRevision}; }

        constexpr Revision resolveRevision(UInt16 deviceRevision, UInt8 pciRevision) const
        {
            if (graphics == GraphicsIP::GC93) {
                return {graphics, enumRevision,
                        family == Family::Renoir && deviceRevision == 0 && pciRevision >= 0x80 && pciRevision <= 0x84};
            }
            if (deviceRevision >= 8) { return {GraphicsIP::GC92, 0x79}; }
            if (family == Family::Picasso) { return {graphics, 0x41}; }
            return {graphics, static_cast<UInt16>(deviceRevision == 1 ? 0x20 : 0x1)};
        }

        constexpr UInt8 diagnosticBits(const Revision& revision) const
        {
            return (family == Family::Picasso ? 1U : 0U) | (revision.graphics == GraphicsIP::GC92 ? 2U : 0U)
                   | (graphics == GraphicsIP::GC93 ? 4U : 0U) | (revision.renoirE ? 8U : 0U)
                   | (family == Family::GreenSardine ? 16U : 0U);
        }
    };

    // vaFamily 是 VA 驱动的解码分类。VCN1 保留硬件描述，现有接入仅支持 VCN2.2。
    inline constexpr Hardware Devices[] = {
        {0x15D8, Family::Picasso,      VideoIP::VCN1,  0, DisplayIP::DCN1,
         SecurityProcessor::PSP10, GraphicsIP::GC91, 0x00},
        {0x15DD, Family::Raven,        VideoIP::VCN1,  0, DisplayIP::DCN1,
         SecurityProcessor::PSP10, GraphicsIP::GC91, 0x00},
        {0x15E7, Family::GreenSardine, VideoIP::VCN22, 5, DisplayIP::DCN2,
         SecurityProcessor::PSP12, GraphicsIP::GC93, 0xA1},
        {0x1636, Family::Renoir,       VideoIP::VCN22, 5, DisplayIP::DCN2,
         SecurityProcessor::PSP12, GraphicsIP::GC93, 0x91},
        {0x1638, Family::GreenSardine, VideoIP::VCN22, 5, DisplayIP::DCN2,
         SecurityProcessor::PSP12, GraphicsIP::GC93, 0xA1},
        {0x164C, Family::Renoir,       VideoIP::VCN22, 5, DisplayIP::DCN2,
         SecurityProcessor::PSP12, GraphicsIP::GC93, 0x91},
    };

    constexpr const Hardware* find(UInt32 deviceID)
    {
        for (const auto& hardware : Devices) {
            if (hardware.deviceID == deviceID) { return &hardware; }
        }
        return nullptr;
    }
}
