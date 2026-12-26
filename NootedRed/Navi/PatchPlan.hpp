// Copyright © 2023-2024 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.
// 从 NootRX 3502570 移植，按映像校验并集中提交字节修改。

#pragma once

#include <ASICProfile.hpp>
#include <Navi/Patterns.hpp>
#include <RadeonImage.hpp>

namespace Navi
{

    // Lilu 按原字节复制序言。保留入口处的空指针分支，避免在跳板中执行未重定位的相对跳转。
    inline UInt8* videoInfoEntry(RadeonImage image, RadeonImage::Address method)
    {
        if (!image.contains(method, 15)) { return nullptr; }
        RadeonImage::Window window{reinterpret_cast<UInt8*>(image.start), image.size};
        auto* entry = reinterpret_cast<UInt8*>(method);
        if (!memcmp(entry, "\x48\x85\xF6\x0F\x84", 5)) {
            auto* error = window.relative(entry + 5);
            if (!window.covers(error, 6) || memcmp(error, "\xB8\xC2\x02\x00\xE0\xC3", 6)) { return nullptr; }
            entry += 9;
        }
        const bool push = entry[4] == 0x53 || (entry[4] == 0x41 && entry[5] >= 0x54 && entry[5] <= 0x57);
        return push && !memcmp(entry, "\x55\x48\x89\xE5", 4) ? entry : nullptr;
    }

    // 同时核对 PSP 私有缓冲区大小字段、分配参数和 CPU 映射输出位置。
    inline UInt32 pspCapacity(RadeonImage::Window method, UInt32 dataOffset)
    {
        if (dataOffset != 0xAF8 && dataOffset != 0xB48) { return 0; }
        UInt8        allocation[] = {0x48, 0xC7, 0x87, 0, 0, 0, 0, 0, 0, 0x10, 0};
        UInt8        output[] = {0x4C, 0x8D, 0x8B, 0, 0,    0, 0,    0x48, 0x8D, 0x83, 0, 0,    0, 0, 0x48, 0x89, 0x04,
                                 0x24, 0xBE, 0,    0, 0x10, 0, 0xBA, 0,    0,    0x10, 0, 0xB9, 1, 0, 0,    0,    0xE8};
        const UInt32 sizeOffset   = dataOffset - 0x20;
        const UInt32 handleOffset = dataOffset + 8;
        memcpy(allocation + 3, &sizeOffset, 4);
        memcpy(output + 3, &dataOffset, 4);
        memcpy(output + 10, &handleOffset, 4);
        const auto* field = method.find(allocation);
        const auto* args  = method.find(output);
        return field && args && field < args && args - field < 0x80 ? 0x100000U : 0;
    }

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

        // 复制长度随固件版本变化。扩大复制范围前核对目标寄存器来自已验证的 PSP 缓冲区。
        bool redirectFirmware(UInt32 length, UInt32 lengthMask, const UInt8* data, UInt32 size, UInt32 dataOffset,
                              UInt32 capacity)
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
            const UInt32 original = RadeonImage::read<UInt32>(block, 8);
            if (size > original) {
                if (size > capacity || block[12] != 0x4C) { return false; }
                const auto                available = static_cast<size_t>(block - image.data);
                const auto                back      = available < 0x200 ? available : 0x200;
                const RadeonImage::Window prefix{block - back, back};
                const UInt8               destination = block[14] & 0x38;
                UInt8                     load[]     = {0x4C, 0x8B, static_cast<UInt8>(0x80 | destination), 0, 0, 0, 0};
                constexpr UInt8           loadMask[] = {0xFF, 0xFF, 0xF8, 0xFF, 0xFF, 0xFF, 0xFF};
                memcpy(load + 3, &dataOffset, 4);
                auto* source = prefix.unique(load, sizeof(load), loadMask);
                if (!source || ((source[2] & 7) != 7 && (source[2] & 7) != 3)) { return false; }
            }
            const auto distance     = reinterpret_cast<uintptr_t>(data) - reinterpret_cast<uintptr_t>(block + 7);
            const auto displacement = static_cast<SInt32>(distance);
            if (static_cast<uintptr_t>(displacement) != distance) { return false; }
            auto* site = reserve(block, block[12] == 0xE8 ? 17 : 20);
            if (!site) { return false; }
            memcpy(site->after, site->before, site->length);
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
