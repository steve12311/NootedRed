#pragma once

#include <UMAProfiles.hpp>
#include <UserCacheResolver.hpp>
#include <VPF/VerifiedPatchPlan.hpp>

namespace MetalUMA
{
    inline constexpr char MetalPath[] = "/System/Library/Frameworks/Metal.framework/Versions/A/Metal";
    inline constexpr UserSharedCache::ImageReference Images[]{{MetalPath, sizeof(MetalPath)}};

    inline constexpr UInt8 WorkingSetOriginal[]{
        0x55, 0x48, 0x89, 0xE5, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x8B, 0x04, 0x07, 0x48, 0x85, 0xC0,
        0x75, 0x0B, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x8B, 0x04, 0x07, 0x5D, 0xC3,
    };
    // 仍从 Metal 的 ivar 元数据取偏移。保留未标记设备的 videoRam 优先规则。
    inline constexpr UInt8 WorkingSetPatched[]{
        0x55, 0x48, 0x89, 0xE5, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x8B, 0x4C, 0x07, 0x10, 0xE3, 0x07,
        0xF6, 0x44, 0x07, 0x02, static_cast<UInt8>(UMAProfiles::MetalMarker >> 16), 0x74, 0x05,
        0x48, 0x8B, 0x4C, 0x07, 0x18, 0x48, 0x91, 0x5D, 0xC3,
    };
    inline constexpr UInt8 FlagOriginal[]{
        0x55, 0x48, 0x89, 0xE5, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x8B, 0x04, 0x07, 0xC1, 0xE8, 0,
        0x83, 0xE0, 0x01, 0x5D, 0xC3,
    };
    inline constexpr UInt8 FlagPatched[]{
        0x55, 0x48, 0x89, 0xE5, 0x31, 0xC0, 0xF7, 0x87, 0, 0, 0, 0, 0, 0, 0, 0,
        0x0F, 0x95, 0xC0, 0x5D, 0xC3, 0x90,
    };
    static_assert(sizeof(WorkingSetOriginal) == sizeof(WorkingSetPatched));
    static_assert(sizeof(FlagOriginal) == sizeof(FlagPatched));

    constexpr UInt32 SiteCount = 3, CodeSize = sizeof(WorkingSetOriginal);
    constexpr UInt32 VideoSlot = 0x18, SharedSlot = 0x40;
    struct Site
    {
        UInt8 original[CodeSize], patched[CodeSize];
        UInt64 address;
        UInt32 size;
    };
    struct Plan
    {
        VPF::VerifiedPatchPlan verified;
        Site sites[SiteCount];
    };

    inline bool matches(const UInt8* observed, const UInt8* expected, UInt32 size,
                        UInt32 reloc, UInt32 secondReloc = CodeSize)
    {
        for (UInt32 i = 0; i < size; ++i) {
            if (i - reloc >= 4 && i - secondReloc >= 4 && observed[i] != expected[i]) { return false; }
        }
        return true;
    }

    inline bool ivars(UserSharedCache::Input& input, const UserSharedCache::Image& image, UInt64 config,
                      UInt32& offset)
    {
        UInt64 fields[4], shared;
        if ((config & 7) != 0 || !image.contains(config, sizeof(fields)) || image.text.contains(config, 1)
            || !image.contains(config + SharedSlot, sizeof(shared))
            || !input.read(config, fields, sizeof(fields)) || !input.read(config + SharedSlot, &shared, sizeof(shared))) {
            return false;
        }
        // _configBits、_deviceBits、_textureRam、_videoRam、_sharedMemorySize 的对象布局。
        if (fields[0] < 0x100 || fields[0] >= 0x10000 || (fields[0] & 7) != 0 || fields[1] != fields[0] + 4
            || fields[2] != fields[0] + 8 || fields[3] != fields[0] + 0x10 || shared != fields[0] + 0x18) {
            return false;
        }
        offset = static_cast<UInt32>(fields[0]);
        return true;
    }

    inline bool resolve(UserSharedCache::Input& input, UInt64 base, UInt32 major, Plan& plan)
    {
        constexpr UInt32 hints[][SiteCount]{
            {0xEF85D, 0xEF8FD, 0x1853E}, {0x115D5D, 0x115DFD, 0x19C9E}, {0x12D19A, 0x12D23A, 0x17A7B},
        };
        if (!UMAProfiles::supports(major)) { return false; }
        input.selectImages(base, Images, 1);
        UserSharedCache::Image image{};
        if (!UserSharedCache::imageForCache(input, base, image, MetalPath, sizeof(MetalPath))) { return false; }
        const auto& positions = hints[major - 23];
        auto& workingSet = plan.sites[0];
        UInt64 config{0};
        UInt32 configOffset{0};
        constexpr UInt32 VideoRel = 7, SharedRel = 23, ConfigRel = 6;
        const auto verifyWorkingSet = [&](UInt64 addr) {
            UInt8 bytes[sizeof(WorkingSetOriginal)];
            if (!input.read(addr, bytes, sizeof(bytes))) { return false; }
            UInt64 configRef;
            if (matches(bytes, WorkingSetOriginal, sizeof(bytes), VideoRel, SharedRel)) {
                UInt64 video, shared;
                if (!UserSharedCache::relativeTarget(addr, VideoRel, bytes, video)
                    || !UserSharedCache::relativeTarget(addr, SharedRel, bytes, shared) || video < VideoSlot
                    || shared != video + (SharedSlot - VideoSlot)) { return false; }
                configRef = video - VideoSlot;
            } else if (!matches(bytes, WorkingSetPatched, sizeof(bytes), ConfigRel)
                       || !UserSharedCache::relativeTarget(addr, ConfigRel, bytes, configRef)) {
                return false;
            }
            if (!ivars(input, image, configRef, configOffset)) { return false; }
            memcpy(workingSet.original, WorkingSetOriginal, sizeof(bytes));
            memcpy(workingSet.patched, WorkingSetPatched, sizeof(bytes));
            workingSet.size = sizeof(bytes);
            config = configRef;
            return UserSharedCache::setRelative(workingSet.original, VideoRel, addr, config + VideoSlot)
                   && UserSharedCache::setRelative(workingSet.original, SharedRel, addr, config + SharedSlot)
                   && UserSharedCache::setRelative(workingSet.patched, ConfigRel, addr, config);
        };
        constexpr UserCacheResolver::ScanAnchor anchor{3, 0xE5};
        if (!UserCacheResolver::scanFunction(input, image.text, sizeof(WorkingSetOriginal), 22,
                [&](const UInt8* bytes) {
                    return matches(bytes, WorkingSetOriginal, 22, VideoRel)
                           || matches(bytes, WorkingSetPatched, 22, ConfigRel);
                }, verifyWorkingSet, workingSet.address, image.address + positions[0], &anchor)) {
            return false;
        }

        for (UInt32 i = 1; i < SiteCount; ++i) {
            const UInt32 shift = i == 1 ? 12 : 10;
            const UInt32 mask = UMAProfiles::MetalMarker | (1U << shift);
            auto& site = plan.sites[i];
            site.size = sizeof(FlagOriginal);
            memcpy(site.original, FlagOriginal, site.size);
            memcpy(site.patched, FlagPatched, site.size);
            site.original[16] = static_cast<UInt8>(shift);
            memcpy(site.patched + 8, &configOffset, sizeof(configOffset));
            memcpy(site.patched + 12, &mask, sizeof(mask));
            const auto verify = [&](UInt64 addr) {
                UInt8 bytes[sizeof(FlagOriginal)];
                if (!input.read(addr, bytes, sizeof(bytes))) { return false; }
                UInt64 target;
                const bool original = matches(bytes, site.original, sizeof(bytes), 7)
                                      && UserSharedCache::relativeTarget(addr, 7, bytes, target) && target == config;
                return (original || memcmp(bytes, site.patched, sizeof(bytes)) == 0)
                       && UserSharedCache::setRelative(site.original, 7, addr, config);
            };
            if (!UserCacheResolver::scanFunction(input, image.text, site.size, site.size,
                    [&](const UInt8* bytes) {
                        return matches(bytes, site.original, site.size, 7) || memcmp(bytes, site.patched, site.size) == 0;
                    },
                    verify, site.address, image.address + positions[i], &anchor)) { return false; }
        }

        auto& verified = plan.verified;
        verified.reset(base, input.cache);
        for (const auto& site : plan.sites) {
            if (!verified.addSite(site.address, site.address - base, site.size, VPF::NoFunction, 0,
                                  site.original, site.patched)) { return false; }
        }
        return true;
    }
}
