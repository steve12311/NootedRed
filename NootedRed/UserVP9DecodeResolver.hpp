// 复用 VCN 视频解析流程，额外核对 VP9 后端调用的虚函数槽位。
#pragma once
#include <UserVideoDecodeResolver.hpp>
#include <UserVP9DecodeData.hpp>
#include <UserVP9DecodeSequoiaData.hpp>
#include <UserVP9DecodeSonomaData.hpp>

namespace UserVP9DecodeResolver
{
    using namespace UserVP9DecodeData;
    static constexpr UInt32 ImageCount   = sizeof(ResolverImages) / sizeof(ResolverImages[0]);
    static constexpr UInt32 PatchCount   = sizeof(Patches) / sizeof(Patches[0]);
    static constexpr UInt32 FunctionCount = sizeof(ResolverFunctions) / sizeof(ResolverFunctions[0]);
    static_assert(PatchCount > 0 && PatchCount <= 32);
    static_assert(MaxPatchSize <= 512);
    static_assert(sizeof(CacheUUID) == 16);

    constexpr UInt32 maxCount(UInt32 first, UInt32 second) { return first > second ? first : second; }

    static constexpr UInt32 MaxSites = maxCount(PatchCount, maxCount(
        sizeof(UserVP9DecodeSequoiaData::Patches) / sizeof(Patches[0]),
        sizeof(UserVP9DecodeSonomaData::Patches) / sizeof(Patches[0])));
    static constexpr UInt32 MaxImages = maxCount(ImageCount, maxCount(
        sizeof(UserVP9DecodeSequoiaData::ResolverImages) / sizeof(ResolverImages[0]),
        sizeof(UserVP9DecodeSonomaData::ResolverImages) / sizeof(ResolverImages[0])));
    static constexpr UInt32 MaxFunctions = maxCount(FunctionCount, maxCount(
        sizeof(UserVP9DecodeSequoiaData::ResolverFunctions) / sizeof(ResolverFunctions[0]),
        sizeof(UserVP9DecodeSonomaData::ResolverFunctions) / sizeof(ResolverFunctions[0])));
    static_assert(MaxSites <= 32);
    static_assert(UserVP9DecodeSequoiaData::MaxPatchSize <= MaxPatchSize);
    static_assert(UserVP9DecodeSonomaData::MaxPatchSize <= MaxPatchSize);

    struct Plan : UserVideoDecodeResolver::ResolvedPlan<MaxImages, MaxFunctions, MaxSites, MaxPatchSize>
    {
        UserSharedCache::Range cache{};
    };

    template<typename Data>
    inline bool resolveSet(UserSharedCache::Input& input, UInt64 base, Plan& plan)
    {
        if (!UserVideoDecodeResolver::resolveSet(input, base, Data::Sites, plan, Data::Images, Data::Functions,
                                                 Data::Locations, true, nullptr, Data::Targets,
                                                 sizeof(Data::Targets) / sizeof(Data::Targets[0])))
        {
            return false;
        }
        for (const auto& slot : Data::Slots) {
            UInt8      field[4];
            UInt64     table, target;
            const auto address = plan.locations[slot.constructor].address + slot.field;
            if (!input.read(address, field, sizeof(field))
                || !UserCacheResolver::relativeTarget(address, 0, field, table)
                || !input.read(table + slot.slot, &target, sizeof(target))
                || target != plan.locations[slot.function].address + slot.offset)
            {
                plan.count = 0;
                return false;
            }
        }
        plan.cache = input.cache;
        plan.reads = input.reads;
        return true;
    }

    inline bool resolve(UserSharedCache::Input& input, UInt64 base, Plan& plan, UInt32 major = 25)
    {
        plan.count = 0;
        return UserPatchProfiles::dispatch(
            major, [&](auto profile) { return resolveSet<typename decltype(profile)::VP9>(input, base, plan); });
    }
}    // namespace UserVP9DecodeResolver
