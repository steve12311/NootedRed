#pragma once

#include <IOKit/IOTypes.h>

namespace ASICProfile
{
    enum class Family { Raven, Picasso, Renoir, GreenSardine, Navi21, Navi22, Navi23 };
    enum class GraphicsIP { GC91, GC92, GC93, GC1030, GC1032, GC1034 };
    enum class DisplayIP { DCN1, DCN2, DCN30, DCN302 };
    enum class VideoIP : UInt32 { VCN1 = 0x0100, VCN22 = 0x0202, VCN3 = 0x0300 };
    enum class SecurityProcessor { PSP10, PSP12, PSP11 };
    enum class Accelerator { X5000, X6000 };
    enum class Memory { UMA, VRAM };

    struct Revision
    {
        GraphicsIP graphics;
        UInt16 enumerated;
        bool renoirE{false};

        constexpr UInt32 maxComputeUnits() const
        {
            return graphics == GraphicsIP::GC93 ? 8 : graphics == GraphicsIP::GC92 ? 3 :
                   graphics == GraphicsIP::GC91 ? 11 : 0;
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

        Accelerator accelerator{Accelerator::X5000};

        constexpr bool integrated() const { return accelerator == Accelerator::X5000; }
        constexpr Memory memory() const { return integrated() ? Memory::UMA : Memory::VRAM; }

        constexpr bool allowsNavi(UInt32 darwin, bool requested) const
        {
            return requested && accelerator == Accelerator::X6000 && darwin <= 25
                   && darwin >= (family == Family::Navi21 ? 20U : 21U);
        }

        constexpr Revision initialRevision() const { return {graphics, enumRevision}; }

        constexpr Revision resolveRevision(UInt16 deviceRevision, UInt8 pciRevision) const
        {
            if (!integrated()) { return initialRevision(); }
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

    // NootRX 3502570 的 PCI 匹配规则。部分 Navi 22 以 Navi 23 的 ID 和 0xDF 修订号上报。
    constexpr Hardware navi(UInt16 deviceID, Family family)
    {
        const bool n21 = family == Family::Navi21;
        const bool n23 = family == Family::Navi23;
        return {deviceID, family, VideoIP::VCN3, 0, n23 ? DisplayIP::DCN302 : DisplayIP::DCN30,
                SecurityProcessor::PSP11, n21 ? GraphicsIP::GC1030 : n23 ? GraphicsIP::GC1034 : GraphicsIP::GC1032,
                static_cast<UInt16>(n21 ? 0x28 : n23 ? 0x3C : 0x32), Accelerator::X6000};
    }

    inline constexpr Hardware NaviDevices[] = {
        navi(0x73A2, Family::Navi21), navi(0x73A3, Family::Navi21), navi(0x73A5, Family::Navi21),
        navi(0x73AB, Family::Navi21), navi(0x73AF, Family::Navi21), navi(0x73BF, Family::Navi21),
        navi(0x73DF, Family::Navi22),
        navi(0x73E0, Family::Navi23), navi(0x73E1, Family::Navi23), navi(0x73E3, Family::Navi23),
        navi(0x73EF, Family::Navi23), navi(0x73FF, Family::Navi23),
    };

    constexpr bool identify(UInt16 deviceID, UInt8 pciRevision, Hardware& result)
    {
        if (const auto* apu = find(deviceID)) {
            result = *apu;
            return true;
        }
        for (const auto& hardware : NaviDevices) {
            if (hardware.deviceID != deviceID) { continue; }
            result = hardware.family == Family::Navi23 && pciRevision == 0xDF ? navi(deviceID, Family::Navi22) : hardware;
            return true;
        }
        return false;
    }
}
