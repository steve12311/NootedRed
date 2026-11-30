// 按驱动路径与完整函数内容解析兼容的共享缓存；仅生成计划，不写入进程。
#pragma once
#include <UserPatchProfiles.hpp>
#include <UserSharedCache.hpp>
#include <UserSurfaceSyncData.hpp>
#include <VPF/FastResolution.hpp>
#include <string.h>

namespace UserSurfaceSyncResolver
{

    using namespace UserSurfaceSyncData;
    using UserSharedCache::Image;
    using UserSharedCache::Input;
    using UserSharedCache::MaxTextSize;
    using UserSharedCache::Range;
    using UserSharedCache::Reader;
    using UserSharedCache::relativeTarget;
    using UserSharedCache::setRelative;
    using UserSharedCache::UserLimit;
    using UserSharedCache::word;
    struct Plan
    {
        static constexpr UInt32 BufferSize = UserSequoiaSurfaceData::MaxPatchSize;
        static_assert(BufferSize >= UserSonomaSurfaceData::MaxPatchSize);
        static_assert(BufferSize >= UserSurfaceSyncData::MaxPatchSize && BufferSize <= 512);
        UserSurfaceSyncData::Patch patches[2]{};
        UInt8                      original[2][BufferSize]{};
        UInt8                      patched[2][BufferSize]{};
        UInt32                     reads{0};
        Input                      input{nullptr, {}};
        Image                      image;
        UInt8                      scan[Input::ScanSize];
        static constexpr UInt32    ImageCapacity =
            sizeof(UserPatchProfiles::Sequoia::SurfaceImages) / sizeof(UserPatchProfiles::Sequoia::SurfaceImages[0]);
        static_assert(ImageCapacity >= sizeof(UserPatchProfiles::Tahoe::SurfaceImages)
                                           / sizeof(UserPatchProfiles::Tahoe::SurfaceImages[0]));
        static_assert(ImageCapacity >= sizeof(UserPatchProfiles::Sonoma::SurfaceImages)
                                           / sizeof(UserPatchProfiles::Sonoma::SurfaceImages[0]));
        UserCacheResolver::ImageBounds surfaceImages[ImageCapacity]{};
    };

    struct InputBudget
    {
        UInt32 reads, bytes, candidates;
        bool   failed;
    };

    inline InputBudget saveBudget(const Input& input)
    {
        return {input.reads, input.bytes, input.candidates, input.failed};
    }

    inline void restoreBudget(Input& input, const InputBudget& budget)
    {
        input.reads      = budget.reads;
        input.bytes      = budget.bytes;
        input.candidates = budget.candidates;
        input.failed     = budget.failed;
    }

    inline bool imageBounds(const Image& image, UserCacheResolver::ImageBounds& bounds)
    {
        if (image.segmentCount > 8) { return false; }
        bounds.address      = image.address;
        bounds.text         = image.text;
        bounds.segmentCount = image.segmentCount;
        for (UInt32 i = 0; i < image.segmentCount; ++i) { bounds.segments[i] = image.segments[i]; }
        return true;
    }

    inline bool imageForCache(Input& input, UInt64 base, Image& image)
    {
        return UserSharedCache::imageForCache(input, base, image, DriverPath, sizeof(DriverPath))
               && image.constantCount != 0 && image.text.size <= MaxTextSize;
    }

    inline bool skipped(UInt32 index, const RelativeField* fields, UInt32 fieldCount)
    {
        for (UInt32 i = 0; i < fieldCount; ++i) {
            if (index >= fields[i].offset && index - fields[i].offset < 4) { return true; }
        }
        return false;
    }

    inline bool matches(Input& input, UInt64 address, const UInt8* expected, UInt32 size,
                        const RelativeField* fields = nullptr, UInt32 fieldCount = 0)
    {
        return UserCacheResolver::matchBytes(input, address, size,
                                             [&](UInt32 index, UInt8 value)
                                             {
                                                 return skipped(index, fields, fieldCount)
                                                        || value == expected[index];
                                             });
    }

    inline bool findFunction(Input& input, const Range& text, const UInt8* expected, UInt32 size, UInt64& found,
                             UInt64 hint = 0)
    {
        if (size < 32) { return false; }
        UserCacheResolver::Prefix prefix;
        for (UInt32 i = 0; i < 32; ++i) { prefix.set(i, expected[i], false); }
        UserCacheResolver::ScanAnchor anchor{};
        const bool                    anchored = prefix.commonAnchor(prefix, anchor);
        return UserCacheResolver::scanFunction(
            input, text, size, 32, [&](const UInt8* bytes) { return memcmp(bytes, expected, 32) == 0; },
            [&](UInt64 address) { return matches(input, address, expected, size); },
            found, hint, anchored ? &anchor : nullptr);
    }

    template<typename Data>
    inline bool verifyCoreReferences(Input& input, const Plan& plan, UInt64 address,
                                     const UserCacheResolver::Function& fn, UInt32 firstRef = 0)
    {
        for (UInt32 i = firstRef; i < fn.originalCount; ++i) {
            const auto& ref = fn.originalRefs[i];
            UInt8       field[4];
            UInt64      actual, expected;
            if (!input.read(address + ref.offset, field, sizeof(field))
                || !relativeTarget(address + ref.offset, 0, field, actual)
                || !UserCacheResolver::target(input, ref, plan.surfaceImages,
                                              sizeof(Data::SurfaceImages) / sizeof(Data::SurfaceImages[0]),
                                              Data::SurfaceImages, nullptr, nullptr, 0, expected, true)
                || (ref.indirect ? !UserCacheResolver::binding(input, actual, ref.indirect, expected) :
                                   actual != expected))
            {
                return false;
            }
        }
        return true;
    }

    template<typename Data>
    inline bool resolveCore(Input& input, UInt64 base, const DevicePatchSet& device, Plan& plan, VPF::FastResolution* fast)
    {
        static_assert(sizeof(Data::Original0) <= Plan::BufferSize && sizeof(Data::Original1) == 10);
        auto& image = plan.image;
        memset(&image, 0, sizeof(image));
        if constexpr (Data::FullDisplayReferences) {
            if (!UserCacheResolver::resolveImages(input, base, Data::SurfaceImages, plan.surfaceImages)) {
                return false;
            }
        }
        if (!imageForCache(input, base, image)) { return false; }

        constexpr UInt32 TotalFunctions = 3;
        constexpr UInt32 SettingsIndex = 0, InitIndex = 1, OverrideIndex = 2;
        UInt64 settings{0}, init{0}, overrideAddress{0}, targets[3]{};
        const UInt8* const   variants[]  = {Data::Original0, device.immediate[0].patched, device.shared[0].patched};
        const RelativeField* links[]     = {Data::OriginalInitLinks, Data::ImmediateInitLinks, Data::SharedInitLinks};
        const auto           matchInitAt = [&](UInt64 address, UInt64* result)
        {
            if (!image.text.contains(address, sizeof(Data::Original0))) { return false; }
            UInt8 initBytes[sizeof(Data::Original0)];
            for (UInt32 variant = 0; variant < 3; ++variant) {
                if (!matches(input, address, variants[variant], sizeof(Data::Original0), links[variant], 3)
                    || !input.read(address, initBytes, sizeof(initBytes)))
                {
                    continue;
                }
                UInt64 candidateTargets[3]{};
                bool   valid = true;
                for (UInt32 k = 0; k < 3; ++k) {
                    valid &= relativeTarget(address, links[variant][k].offset, initBytes,
                                            candidateTargets[links[variant][k].target]);
                }
                UInt8 constant[4];
                valid = valid && candidateTargets[1] == settings && image.constant(candidateTargets[0])
                        && input.read(candidateTargets[0], constant, sizeof(constant)) && word(constant) == 0x40400000
                        && image.text.contains(candidateTargets[2], sizeof(NativeDump))
                        && matches(input, candidateTargets[2], NativeDump, sizeof(NativeDump));
                if (valid) {
                    memcpy(result, candidateTargets, sizeof(candidateTargets));
                    return true;
                }
            }
            return false;
        };
        const auto matchSettingsAt = [&](UInt64 address)
        {
            if constexpr (Data::FullDisplayReferences) {
                const auto& fn = Data::SurfaceFunctions[2];
                using Patch    = UserSurfaceSyncData::Patch;
                return UserCacheResolver::matches(input, address, fn, 0, false, static_cast<const Patch*>(nullptr),
                                                  nullptr, 0)
                       && verifyCoreReferences<Data>(input, plan, address, fn);
            }
            return matches(input, address, Data::NativeOverride, sizeof(Data::NativeOverride));
        };
        const auto findSettings = [&]
        {
            if constexpr (Data::FullDisplayReferences) {
                const auto&               fn = Data::SurfaceFunctions[2];
                UserCacheResolver::Prefix prefix;
                for (UInt32 i = 0; i < 32; ++i) {
                    prefix.set(i, fn.original[i], UserCacheResolver::skipped(i, fn.originalRefs, fn.originalCount));
                }
                UserCacheResolver::ScanAnchor anchor{};
                return UserCacheResolver::scanFunction(
                    input, image.text, fn.size, 32, [&](const UInt8* bytes) { return prefix.matches(bytes); },
                    matchSettingsAt, settings, image.address + Data::NativeOverrideRVA,
                    prefix.commonAnchor(prefix, anchor) ? &anchor : nullptr);
            }
            return findFunction(input, image.text, Data::NativeOverride, sizeof(Data::NativeOverride), settings,
                                image.address + Data::NativeOverrideRVA);
        };
        const auto matchOverrideAt = [&](UInt64 address)
        {
            UInt8 bytes[sizeof(Data::Original1)];
            if (!image.text.contains(address, sizeof(bytes)) || !input.read(address, bytes, sizeof(bytes))) {
                return false;
            }
            const bool original = memcmp(bytes, Data::Original1, 6) == 0;
            const bool patched  = bytes[0] == 0xE9 && memcmp(bytes + 5, Data::Patched1 + 5, 5) == 0;
            UInt64     target{0};
            if ((!original && !patched) || !relativeTarget(address, original ? 6 : 1, bytes, target)
                || target != (original ? settings : init + Data::OverrideEntryInInit))
            {
                return false;
            }
            if constexpr (Data::FullDisplayReferences) {
                const auto& fn = Data::SurfaceFunctions[1];
                if (!image.text.contains(address, fn.size)) { return false; }
                return UserCacheResolver::matchBytes(input, address, fn.size,
                                                     [&](UInt32 i, UInt8 value)
                                                     {
                                                         return i < sizeof(bytes) || value == fn.original[i]
                                                                || UserCacheResolver::skipped(i, fn.originalRefs + 1,
                                                                                              fn.originalCount - 1);
                                                     })
                       && verifyCoreReferences<Data>(input, plan, address, fn, 1);
            }
            return true;
        };

        UInt32                           functionImages[TotalFunctions]{};
        UserCacheResolver::KnownLocation known[TotalFunctions]{};
        const auto                       budget = saveBudget(input);
        bool                             hot    = false;
        if (fast) {
            fast->restart();
            UserCacheResolver::ImageBounds          bounds{};
            const UserCacheResolver::ImageReference refs[1] = {{DriverPath, sizeof(DriverPath)}};
            if (imageBounds(image, bounds)
                && fast->observeImages(input.cache.address, input.cache.size, &bounds, refs, 1)
                && fast->lookup(VPF::FunctionGroup::DisplayCore, functionImages, TotalFunctions, known))
            {
                hot                       = true;
                const auto& settingsKnown = known[SettingsIndex];
                if (settingsKnown.address == 0 || settingsKnown.patched
                    || !image.text.contains(settingsKnown.address, sizeof(Data::NativeOverride))
                    || !matchSettingsAt(settingsKnown.address))
                {
                    hot = false;
                }
                else {
                    settings = settingsKnown.address;
                }
                if (hot) {
                    const auto& initKnown = known[InitIndex];
                    init                  = initKnown.address;
                    if (initKnown.address == 0 || initKnown.patched
                        || !image.text.contains(initKnown.address, sizeof(Data::Original0))
                        || !matchInitAt(init, targets))
                    {
                        hot = false;
                    }
                }
                if (hot) {
                    const auto& overrideKnown = known[OverrideIndex];
                    overrideAddress           = overrideKnown.address;
                    if (overrideKnown.address == 0 || overrideKnown.patched
                        || !image.text.contains(overrideKnown.address, sizeof(Data::Original1))
                        || !matchOverrideAt(overrideAddress))
                    {
                        hot = false;
                    }
                }
                if (!hot) {
                    restoreBudget(input, budget);
                    fast->rejectHot();
                }
            }
        }

        if (!hot) {
            if (!findSettings()) { return false; }
            if (!UserCacheResolver::scanFunction(
                    input, image.text, sizeof(Data::Original0), 32,
                    [&](const UInt8* bytes)
                    {
                        for (auto* variant : variants) {
                            if (memcmp(bytes, variant, 32) == 0) { return true; }
                        }
                        return false;
                    },
                    [&](UInt64 address) { return matchInitAt(address, targets); }, init, image.address + Data::InitRVA))
            {
                return false;
            }
            if (!UserCacheResolver::scanFunction(
                    input, image.text, sizeof(Data::Original1), sizeof(Data::Original1),
                    [&](const UInt8* bytes)
                    {
                        return memcmp(bytes, Data::Original1, 6) == 0
                               || (bytes[0] == 0xE9 && memcmp(bytes + 5, Data::Patched1 + 5, 5) == 0);
                    },
                    matchOverrideAt, overrideAddress, image.address + Data::OverrideRVA))
            {
                return false;
            }
            if (fast) {
                UserCacheResolver::KnownLocation locations[TotalFunctions]{};
                locations[SettingsIndex] = {settings, false};
                locations[InitIndex]     = {init, false};
                locations[OverrideIndex] = {overrideAddress, false};
                fast->publish(VPF::FunctionGroup::DisplayCore, locations, functionImages, TotalFunctions);
            }
        }
        const auto* source = device.shared;
        const auto* patchedLinks = Data::SharedInitLinks;
        memcpy(plan.original[0], Data::Original0, sizeof(Data::Original0));
        memcpy(plan.patched[0], source[0].patched, sizeof(Data::Original0));
        for (UInt32 k = 0; k < 3; ++k) {
            if (!setRelative(plan.original[0], Data::OriginalInitLinks[k].offset, init,
                             targets[Data::OriginalInitLinks[k].target])
                || !setRelative(plan.patched[0], patchedLinks[k].offset, init, targets[patchedLinks[k].target]))
            {
                return false;
            }
        }
        memcpy(plan.original[1], Data::Original1, sizeof(Data::Original1));
        memcpy(plan.patched[1], Data::Patched1, sizeof(Data::Patched1));
        if (!setRelative(plan.original[1], 6, overrideAddress, settings)
            || !setRelative(plan.patched[1], 1, overrideAddress, init + Data::OverrideEntryInInit))
        {
            return false;
        }
        const UInt64 addresses[] = {init, overrideAddress};
        const UInt32 lengths[] = {sizeof(Data::Original0), sizeof(Data::Original1)};
        for (UInt32 i = 0; i < 2; ++i) {
            const auto length = lengths[i];
            if (!input.cache.contains(addresses[i], length)) { return false; }
            plan.patches[i] = {addresses[i] - base, plan.original[i], plan.patched[i], static_cast<UInt32>(length)};
        }
        plan.reads = input.reads;
        return true;
    }

    inline bool selectMetalImages(Input& input, UInt64 base, UInt32 major)
    {
        return UserPatchProfiles::dispatch(major,
                                           [&](auto profile)
                                           {
                                               using Data = decltype(profile);
                                               input.selectImages(base, Data::SurfaceImages,
                                                                  sizeof(Data::SurfaceImages)
                                                                      / sizeof(Data::SurfaceImages[0]));
                                               return true;
                                           });
    }

    inline bool resolveMetal(Input& input, UInt64 base, UInt32 deviceID, Plan& plan, UInt32 major,
                             VPF::FastResolution* fast = nullptr)
    {
        return UserPatchProfiles::dispatch(major,
                                           [&](auto profile)
                                           {
                                               using Data = decltype(profile);
                                               DevicePatchSet device{};
                                               return Data::surfaceDevice(deviceID, device)
                                                      && resolveCore<Data>(input, base, device, plan, fast);
                                           });
    }

    inline bool resolveSequoia(Input& input, UInt64 base, UInt32 deviceID, Plan& plan,
                               VPF::FastResolution* fast = nullptr)
    {
        return resolveMetal(input, base, deviceID, plan, 24, fast);
    }

    inline bool resolveSequoia(Reader reader, UInt64 base, UInt32 deviceID, Plan& plan,
                               VPF::FastResolution* fast = nullptr)
    {
        plan.input            = {reader, {}};
        plan.input.scanBuffer = plan.scan;
        return resolveSequoia(plan.input, base, deviceID, plan, fast);
    }

} // namespace UserSurfaceSyncResolver
