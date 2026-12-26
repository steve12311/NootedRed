// Copyright © 2023-2024 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.
// 从 NootRX 3502570 移植，按映像校验并集中提交字节修改。

#pragma once

#include <Navi/Patterns.hpp>
#include <RadeonImage.hpp>

namespace Navi
{

    class PatchPlan
    {
        struct Site
        {
            UInt8* address;
            size_t length;
            UInt8  before[32], after[32];
        };
        RadeonImage::Window image;
        Site                sites[11];
        size_t              count{0};

        Site* reserve(UInt8* address, size_t length)
        {
            if (!address || count == arrsize(sites) || length > sizeof(Site::before) || !image.covers(address, length))
            {
                return nullptr;
            }
            for (size_t i = 0; i < count; ++i) {
                if (address < sites[i].address + sites[i].length && sites[i].address < address + length) {
                    return nullptr;
                }
            }
            auto& site   = sites[count++];
            site.address = address;
            site.length  = length;
            memcpy(site.before, address, length);
            return &site;
        }

    public:
        explicit PatchPlan(RadeonImage mapped) :
            image{reinterpret_cast<UInt8*>(mapped.start), mapped.size}
        { }

        template<size_t N>
        bool add(const UInt8 (&find)[N], const UInt8 (&replace)[N], const UInt8* mask = nullptr,
                 const UInt8* replaceMask = nullptr)
        {
            auto* site = reserve(image.unique(find, N, mask), N);
            if (!site) { return false; }
            for (size_t i = 0; i < N; ++i) {
                const auto bits = replaceMask ? replaceMask[i] : 0xFF;
                site->after[i]  = static_cast<UInt8>((site->before[i] & ~bits) | (replace[i] & bits));
            }
            return true;
        }

        // 保留驱动自己的复制调用。仅当已有长度足够且源地址可用 RIP 相对寻址时替换。
        bool redirectFirmware(UInt32 length, UInt32 lengthMask, const UInt8* data, UInt32 size)
        {
            UInt8 pattern[12] = {0x48, 0x8D, 0x35, 0, 0, 0, 0, 0xBA};
            UInt8 mask[12]    = {0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0xFF};
            memcpy(pattern + 8, &length, 4);
            memcpy(mask + 8, &lengthMask, 4);
            auto* block = image.unique(pattern, sizeof(pattern), mask);
            if (!data || !size || !block || !image.covers(block, 17)) { return false; }
            if (block[12] != 0xE8
                && !(image.covers(block, 20) && block[12] == 0x4C && block[13] == 0x89 && (block[14] & 0xC7) == 0xC7
                     && block[15] == 0xE8))
            {
                return false;
            }
            UInt32 capacity;
            memcpy(&capacity, block + 8, 4);
            if (size > capacity) { return false; }
            const auto distance     = reinterpret_cast<uintptr_t>(data) - reinterpret_cast<uintptr_t>(block + 7);
            const auto displacement = static_cast<SInt32>(distance);
            if (static_cast<uintptr_t>(displacement) != distance) { return false; }
            auto* site = reserve(block, sizeof(pattern));
            if (!site) { return false; }
            memcpy(site->after, site->before, sizeof(pattern));
            memcpy(site->after + 3, &displacement, 4);
            memcpy(site->after + 8, &size, 4);
            return true;
        }

        bool verify() const
        {
            for (size_t i = 0; i < count; ++i) {
                if (memcmp(sites[i].address, sites[i].before, sites[i].length)) { return false; }
            }
            return true;
        }

        void apply() const
        {
            for (size_t i = 0; i < count; ++i) { memcpy(sites[i].address, sites[i].after, sites[i].length); }
        }
    };

    inline bool planHWLibs(PatchPlan& plan, ASICProfile::Family family, bool bigSur, bool ventura, bool sonoma144)
    {
        if (family == ASICProfile::Family::Navi21) {
            return bigSur ?
                       plan.add(kSmu1107CheckFwVersionNavi21Original, kSmu1107CheckFwVersionNavi21Patched,
                                kSmu1107CheckFwVersionNavi21OriginalMask, kSmu1107CheckFwVersionNavi21PatchedMask) :
                       plan.add(kSmu1107CheckFwVersionNavi21Original_12, kSmu1107CheckFwVersionNavi21Patched_12,
                                kSmu1107CheckFwVersionNavi21OriginalMask_12,
                                kSmu1107CheckFwVersionNavi21PatchedMask_12);
        }
        if (!plan.add(kSmu1107CheckFwVersionOriginal, kSmu1107CheckFwVersionPatched, kSmu1107CheckFwVersionOriginalMask,
                      kSmu1107CheckFwVersionPatchedMask))
        {
            return false;
        }
        if (family == ASICProfile::Family::Navi23) { return true; }
        if (family != ASICProfile::Family::Navi22
            || !plan.add(kGcSwInitOriginal, kGcSwInitPatched, kGcSwInitOriginalMask, kGcSwInitPatchedMask))
        {
            return false;
        }
        if (sonoma144) {
            return plan.add(kGcSetFwEntryInfoOriginal14_4, kGcSetFwEntryInfoPatched14_4,
                            kGcSetFwEntryInfoOriginalMask14_4, kGcSetFwEntryInfoPatchedMask14_4)
                   && plan.add(kPspSwInit1Original14_4, kPspSwInit1Patched14_4, kPspSwInit1OriginalMask14_4,
                               kPspSwInit1PatchedMask14_4)
                   && plan.add(kPspSwInit2Original14_4, kPspSwInit2Patched14_4, kPspSwInit2OriginalMask14_4,
                               kPspSwInit2PatchedMask14_4)
                   && plan.add(kPspSwInit3Original14_4, kPspSwInit3Patched14_4)
                   && plan.add(kSdmaInitFunctionPointerOriginal14_4, kSdmaInitFunctionPointerPatched14_4,
                               kSdmaInitFunctionPointerOriginalMask14_4);
        }
        return plan.add(kGcSetFwEntryInfoOriginal, kGcSetFwEntryInfoPatched, kGcSetFwEntryInfoOriginalMask,
                        kGcSetFwEntryInfoPatchedMask)
               && plan.add(kPspSwInit1Original, kPspSwInit1Patched, kPspSwInit1OriginalMask, kPspSwInit1PatchedMask)
               && plan.add(kPspSwInit2Original, kPspSwInit2Patched, kPspSwInit2OriginalMask, kPspSwInit2PatchedMask)
               && plan.add(kPspSwInit3Original, kPspSwInit3Patched, kPspSwInit3OriginalMask, kPspSwInit3PatchedMask)
               && (!ventura
                   || plan.add(kSdmaInitFunctionPointerOriginal, kSdmaInitFunctionPointerPatched,
                               kSdmaInitFunctionPointerOriginalMask));
    }

}    // namespace Navi
