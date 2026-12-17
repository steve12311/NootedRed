// Darwin 23/24/25 仅在此选择参考数据；解析、核验和安装流程由公共实现负责。
#pragma once
#include <UserSequoiaSurfaceData.hpp>
#include <UserSequoiaVideoData.hpp>
#include <UserSonomaSurfaceData.hpp>
#include <UserSonomaVideoData.hpp>
#include <UserSurfaceSyncData.hpp>
#include <UserVTRDDCandidateData.hpp>
#include <UserVideoDecodeData.hpp>

namespace UserVP9DecodeSonomaData { struct Profile; }
namespace UserVP9DecodeSequoiaData { struct Profile; }
namespace UserVP9DecodeData { struct Profile; }
namespace UserPatchProfiles
{

    struct SonomaData
    {
        static inline constexpr auto& Original0          = UserSonomaSurfaceData::Original0;
        static inline constexpr auto& Original1          = UserSonomaSurfaceData::Original1;
        static inline constexpr auto& Patched0     = UserSonomaSurfaceData::Patched0;
        static inline constexpr auto& Patched1           = UserSonomaSurfaceData::Patched1;
        static inline constexpr auto& NativeOverride     = UserSonomaSurfaceData::ResolverOriginal2;
        static inline constexpr auto& SurfaceImages      = UserSonomaSurfaceData::ResolverImages;
        static inline constexpr auto& SurfaceFunctions   = UserSonomaSurfaceData::ResolverFunctions;
        static inline constexpr auto& VideoImages        = UserSonomaVideoData::ResolverImages;
        static inline constexpr auto& VideoFunctions     = UserSonomaVideoData::ResolverFunctions;
        static inline constexpr auto& VideoLocations     = UserSonomaVideoData::ResolverLocations;
        static inline constexpr auto& VideoTargets       = UserSonomaVideoData::SectionTargets;
        static inline constexpr auto  FairPlayDecodeMask = UserSonomaVideoData::FairPlayDecodeMask;
        static inline constexpr auto& VideoPCISite = UserSonomaVideoData::PCISite;
        static inline constexpr auto& VideoPatches = UserSonomaVideoData::Patches;
        static inline constexpr auto& VideoDevices = UserSonomaVideoData::DeviceIDs;
        static inline constexpr auto  SurfacePCIOffset= UserSonomaSurfaceData::PCISite[1];
        static inline constexpr auto& SurfaceDevices= UserSonomaSurfaceData::DeviceIDs;
        using VTRDD                                      = UserVTRDDCandidateData::Sonoma::Profile;
        using VP9                                        = UserVP9DecodeSonomaData::Profile;
    };

    struct SequoiaData
    {
        static inline constexpr auto& Original0          = UserSequoiaSurfaceData::Original0;
        static inline constexpr auto& Original1          = UserSequoiaSurfaceData::Original1;
        static inline constexpr auto& Patched0     = UserSequoiaSurfaceData::Patched0;
        static inline constexpr auto& Patched1           = UserSequoiaSurfaceData::Patched1;
        static inline constexpr auto& NativeOverride     = UserSequoiaSurfaceData::ResolverOriginal2;
        static inline constexpr auto& SurfaceImages      = UserSequoiaSurfaceData::ResolverImages;
        static inline constexpr auto& SurfaceFunctions   = UserSequoiaSurfaceData::ResolverFunctions;
        static inline constexpr auto& VideoImages        = UserSequoiaVideoData::ResolverImages;
        static inline constexpr auto& VideoFunctions     = UserSequoiaVideoData::ResolverFunctions;
        static inline constexpr auto& VideoLocations     = UserSequoiaVideoData::ResolverLocations;
        static inline constexpr auto& VideoTargets       = UserSequoiaVideoData::SectionTargets;
        static inline constexpr auto  FairPlayDecodeMask = UserSequoiaVideoData::FairPlayDecodeMask;
        static inline constexpr auto& VideoPCISite = UserSequoiaVideoData::PCISite;
        static inline constexpr auto& VideoPatches = UserSequoiaVideoData::Patches;
        static inline constexpr auto& VideoDevices = UserSequoiaVideoData::DeviceIDs;
        static inline constexpr auto  SurfacePCIOffset= UserSequoiaSurfaceData::PCISite[1];
        static inline constexpr auto& SurfaceDevices= UserSequoiaSurfaceData::DeviceIDs;
        using VTRDD                                      = UserVTRDDCandidateData::Sequoia::Profile;
        using VP9                                        = UserVP9DecodeSequoiaData::Profile;
    };

    template<typename Data>
    struct SectionProfile : Data
    {
        static constexpr bool                               FullDisplayReferences = true;
        static constexpr auto&                              Functions             = Data::SurfaceFunctions;
        static constexpr UserSurfaceSyncData::RelativeField OriginalInitLinks[]   = {
            {Functions[0].originalRefs[0].offset, 0},
            {Functions[0].originalRefs[1].offset, 1},
            {Functions[0].originalRefs[2].offset, 2},
        };
        static constexpr UserSurfaceSyncData::RelativeField SharedInitLinks[] = {
            {Functions[0].patchedRefs[0].offset, 0},
            {Functions[0].patchedRefs[1].offset, 2},
            {Functions[0].patchedRefs[2].offset, 1},
        };
        static constexpr auto  OverrideEntryInInit    = Functions[1].patchedRefs[0].rva - Functions[0].rva;
        static constexpr auto  InitRVA                = Functions[0].rva;
        static constexpr auto  OverrideRVA            = Functions[1].rva;
        static constexpr auto  NativeOverrideRVA      = Functions[2].rva;
        static constexpr UInt32 VideoTargetCount   = sizeof(Data::VideoTargets) / sizeof(Data::VideoTargets[0]);
    };

    using Sonoma  = SectionProfile<SonomaData>;
    using Sequoia = SectionProfile<SequoiaData>;

    struct Tahoe
    {
        static constexpr bool FullDisplayReferences = false;
        static constexpr UserCacheResolver::ImageReference MetalImages[] = {
            {UserSurfaceSyncData::DriverPath, sizeof(UserSurfaceSyncData::DriverPath)},
        };
        using VTRDD                                          = UserVTRDDCandidateData::Tahoe::Profile;
        using VP9                                            = UserVP9DecodeData::Profile;
        static inline constexpr auto& Original0              = UserSurfaceSyncData::Original0;
        static inline constexpr auto& Original1              = UserSurfaceSyncData::Original1;
        static inline constexpr auto& Patched1               = UserSurfaceSyncData::Patched1;
        static inline constexpr auto& NativeOverride         = UserSurfaceSyncData::NativeOverride;
        static inline constexpr auto& OriginalInitLinks      = UserSurfaceSyncData::OriginalInitLinks;
        static inline constexpr auto& SharedInitLinks        = UserSurfaceSyncData::SharedInitLinks;
        static inline constexpr auto& SurfaceImages          = MetalImages;
        static inline constexpr auto& VideoImages            = UserVideoDecodeData::ResolverImages;
        static inline constexpr auto& VideoFunctions         = UserVideoDecodeData::ResolverFunctions;
        static inline constexpr auto& VideoLocations         = UserVideoDecodeData::ResolverLocations;
        static inline constexpr auto  OverrideEntryInInit    = UserSurfaceSyncData::OverrideEntryInInit;
        static inline constexpr auto  InitRVA                = UserSurfaceSyncData::InitRVA;
        static inline constexpr auto  OverrideRVA            = UserSurfaceSyncData::OverrideRVA;
        static inline constexpr auto  NativeOverrideRVA      = UserSurfaceSyncData::NativeOverrideRVA;
        static inline constexpr auto  FairPlayDecodeMask     = UserVideoDecodeData::FairPlayDecodeMask;
        static inline constexpr const UserCacheSectionData::Target* VideoTargets       = nullptr;
        static inline constexpr UInt32                              VideoTargetCount   = 0;
        static inline constexpr auto& VideoPCISite    = UserVideoDecodeData::PCISite;
        static inline constexpr auto  SurfacePCIOffset= UserSurfaceSyncData::PCISite[1];
        static inline constexpr auto& SurfaceDevices  = UserSurfaceSyncData::DeviceIDs;
        static inline constexpr auto& Patched0        = UserSurfaceSyncData::SrdSharedPatched0;
        static inline constexpr auto& VideoPatches    = UserVideoDecodeData::Patches;
        static inline constexpr auto& VideoDevices    = UserVideoDecodeData::DeviceIDs;
    };

    template<typename Callback>
    inline bool dispatch(UInt32 major, const Callback& callback)
    {
        if (major == 23) { return callback(Sonoma{}); }
        if (major == 24) { return callback(Sequoia{}); }
        if (major == 25) { return callback(Tahoe{}); }
        return false;
    }

}    // namespace UserPatchProfiles
