// 完整的重排 Metal 缓存，用于生产 Hook 的事务故障注入。
#include <algorithm>
namespace MetalFixture
{

#include "user-cache-dynamic.hpp"
    static UserSurfaceSyncResolver::Plan         plan;
    static void setupTahoe(unsigned device)
    {
        using namespace UserSurfaceSyncData;
        const auto& refs = UserPatchProfiles::Tahoe::SurfaceImages;
        constexpr UserCacheResolver::Function settingsFunction[] = {
            {0, NativeOverrideRVA, NativeOverride, sizeof(NativeOverride), nullptr, 0, nullptr, 0},
        };
        cache(refs, settingsFunction);
        const auto image = imageAddresses[0];
        const auto init = image + 0x21000, overrideAddress = image + 0x21100;
        const auto settings = functionAddresses[0], dump = image + 0x27000;
        put(init, Original0, sizeof(Original0));
        put(overrideAddress, Original1, sizeof(Original1));
        put(settings, NativeOverride, sizeof(NativeOverride));
        put(dump, NativeDump, sizeof(NativeDump));
        word32(image + 0x71064, 0x40400000);
        const uint64_t targets[] = {image + 0x71064, settings, dump};
        for (auto link : OriginalInitLinks) { rel(init, link.offset, targets[link.target]); }
        rel(overrideAddress, 6, settings);
        plan = {};
        plan.input = {reader, {}};
        plan.input.scanBuffer = plan.scan;
        assert(UserSurfaceSyncResolver::resolveMetal(plan.input, base, device, plan, 25));
    }

    template<typename Data, size_t Images, size_t Functions>
    static void setupProfile(unsigned device, unsigned major, const UserCacheResolver::ImageReference (&images)[Images],
                             const UserCacheResolver::Function (&functions)[Functions])
    {
        cache(images, functions, true);
        const auto constant = imageAddresses[0] + 0x71064;
        rel(functionAddresses[0], functions[0].originalRefs[0].offset, constant);
        word32(constant, 0x40400000);
        const auto dump = imageAddresses[0] + 0x6e000;
        rel(functionAddresses[0], functions[0].originalRefs[2].offset, dump);
        put(dump, UserSurfaceSyncData::NativeDump, sizeof(UserSurfaceSyncData::NativeDump));
        plan                  = {};
        plan.input            = {reader, {}};
        plan.input.scanBuffer = plan.scan;
        assert(UserSurfaceSyncResolver::resolveMetal(plan.input, base, device, plan, major));
    }

    static void setupOS(unsigned device, unsigned major)
    {
        if (major == 25) {
            setupTahoe(device);
            return;
        }
        if (major == 23) {
            setupProfile<UserPatchProfiles::Sonoma>(device, major, UserSonomaSurfaceData::ResolverImages, UserSonomaSurfaceData::ResolverFunctions);
        }
        else {
            assert(major == 24);
            setupProfile<UserPatchProfiles::Sequoia>(device, major, UserSequoiaSurfaceData::ResolverImages, UserSequoiaSurfaceData::ResolverFunctions);
        }
    }

}    // namespace MetalFixture
