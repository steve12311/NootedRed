// 用既有 Video Resolver 生成只读补丁计划；只读合成夹具，不访问系统缓存。
// 编译时把旧提交的 UserVideoDecodeResolver.hpp 放到 -I 搜索路径首位；生成的补丁数据头来自当前树。
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

static std::map<std::string, unsigned> properties;
#include "UserSharedCache.hpp"
#include "UserCacheResolver.hpp"
#include "UserCacheSectionData.hpp"
#include "user-cache-dynamic.hpp"
#include "UserVideoDecodeResolver.hpp"

static bool first = true;

static void hex(const UInt8* bytes, UInt32 size)
{
    std::putchar('"');
    for (UInt32 i = 0; i < size; ++i) { std::printf("%02X", bytes[i]); }
    std::putchar('"');
}

template<typename Patch>
static void emit(const char* feature, const char* os, UInt32 device, UInt64 baseAddress, UInt32 reads,
                 const Patch* patches, UInt32 count)
{
    if (!first) { std::putchar(','); }
    first = false;
    std::printf("{\"feature\":\"%s\",\"os\":\"%s\",\"deviceID\":%u,\"base\":\"0x%016llX\",\"reads\":%u,\"sites\":[",
                feature, os, device, static_cast<unsigned long long>(baseAddress), reads);
    for (UInt32 i = 0; i < count; ++i) {
        const auto& patch = patches[i];
        if (i) { std::putchar(','); }
        std::printf("{\"offset\":\"0x%016llX\",\"size\":%u,\"original\":", static_cast<unsigned long long>(patch.offset),
                    patch.size);
        hex(patch.original, patch.size);
        std::printf(",\"replacement\":");
        hex(patch.patched, patch.size);
        std::putchar('}');
    }
    std::printf("]}");
}

template<typename Data>
static void video(const char* os, UInt32 major, const auto& devices)
{
    for (const auto& device : devices) {
        cache(Data::VideoImages, Data::VideoFunctions, true, Data::VideoTargets, Data::VideoTargetCount);
        UserSharedCache::Input input{reader, {}};
        UInt8                    scan[UserSharedCache::Input::ScanSize];
        input.scanBuffer = scan;
        UserVideoDecodeResolver::Plan plan;
        assert(UserVideoDecodeResolver::resolve(input, base, device.patches, plan, major));
        emit("Vcn2Decode", os, device.deviceID, base, plan.reads, plan.patches,
             sizeof(plan.patches) / sizeof(plan.patches[0]));
    }
}

int main()
{
    std::printf("{\"schemaVersion\":1,\"kind\":\"vpf.video-legacy\",\"plans\":[");
    video<UserPatchProfiles::Sonoma>("Darwin23", 23, UserSonomaVideoData::DevicePatches);
    video<UserPatchProfiles::Sequoia>("Darwin24", 24, UserSequoiaVideoData::DevicePatches);
    video<UserPatchProfiles::Tahoe>("Darwin25", 25, UserVideoDecodeData::DevicePatches);
    std::printf("]}\n");
    return 0;
}
