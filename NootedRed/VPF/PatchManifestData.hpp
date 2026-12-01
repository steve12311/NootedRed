// 由 tools/vpf/generate_manifest.py 生成，不手工编辑。
#pragma once
#include <VPF/PatchManifest.hpp>
#include <UserVideoDecodeData.hpp>
#include <UserSequoiaVideoData.hpp>
#include <UserSonomaVideoData.hpp>
#include <UserSurfaceSyncData.hpp>
#include <UserSequoiaSurfaceData.hpp>
#include <UserSonomaSurfaceData.hpp>
#include <MetalTopologyOriginal.inc>

namespace VPF
{
namespace ManifestData
{

inline constexpr auto Sites_Vcn2Decode_Darwin23_15E7 = makeSites(UserSonomaVideoData::Patches, UserSonomaVideoData::ResolverLocations, UserSonomaVideoData::PCISite, 0x15E7);
inline constexpr auto Sites_Vcn2Decode_Darwin23_1636 = makeSites(UserSonomaVideoData::Patches, UserSonomaVideoData::ResolverLocations, UserSonomaVideoData::PCISite, 0x1636);
inline constexpr auto Sites_Vcn2Decode_Darwin23_1638 = makeSites(UserSonomaVideoData::Patches, UserSonomaVideoData::ResolverLocations, UserSonomaVideoData::PCISite, 0x1638);
inline constexpr auto Sites_Vcn2Decode_Darwin23_164C = makeSites(UserSonomaVideoData::Patches, UserSonomaVideoData::ResolverLocations, UserSonomaVideoData::PCISite, 0x164C);
inline constexpr auto Sites_Vcn2Decode_Darwin24_15E7 = makeSites(UserSequoiaVideoData::Patches, UserSequoiaVideoData::ResolverLocations, UserSequoiaVideoData::PCISite, 0x15E7);
inline constexpr auto Sites_Vcn2Decode_Darwin24_1636 = makeSites(UserSequoiaVideoData::Patches, UserSequoiaVideoData::ResolverLocations, UserSequoiaVideoData::PCISite, 0x1636);
inline constexpr auto Sites_Vcn2Decode_Darwin24_1638 = makeSites(UserSequoiaVideoData::Patches, UserSequoiaVideoData::ResolverLocations, UserSequoiaVideoData::PCISite, 0x1638);
inline constexpr auto Sites_Vcn2Decode_Darwin24_164C = makeSites(UserSequoiaVideoData::Patches, UserSequoiaVideoData::ResolverLocations, UserSequoiaVideoData::PCISite, 0x164C);
inline constexpr auto Sites_Vcn2Decode_Darwin25_15E7 = makeSites(UserVideoDecodeData::Patches, UserVideoDecodeData::ResolverLocations, UserVideoDecodeData::PCISite, 0x15E7);
inline constexpr auto Sites_Vcn2Decode_Darwin25_1636 = makeSites(UserVideoDecodeData::Patches, UserVideoDecodeData::ResolverLocations, UserVideoDecodeData::PCISite, 0x1636);
inline constexpr auto Sites_Vcn2Decode_Darwin25_1638 = makeSites(UserVideoDecodeData::Patches, UserVideoDecodeData::ResolverLocations, UserVideoDecodeData::PCISite, 0x1638);
inline constexpr auto Sites_Vcn2Decode_Darwin25_164C = makeSites(UserVideoDecodeData::Patches, UserVideoDecodeData::ResolverLocations, UserVideoDecodeData::PCISite, 0x164C);
inline constexpr auto Sites_DisplaySRD_Darwin23_1638 = makeSites(UserSonomaSurfaceData::Patches, UserSonomaSurfaceData::ResolverLocations, UserSonomaSurfaceData::PCISite, 0x1638);
inline constexpr auto Sites_DisplaySRD_Darwin23_15D8 = makeSites(UserSonomaSurfaceData::Patches, UserSonomaSurfaceData::ResolverLocations, UserSonomaSurfaceData::PCISite, 0x15D8);
inline constexpr auto Sites_DisplaySRD_Darwin23_15DD = makeSites(UserSonomaSurfaceData::Patches, UserSonomaSurfaceData::ResolverLocations, UserSonomaSurfaceData::PCISite, 0x15DD);
inline constexpr auto Sites_DisplaySRD_Darwin23_15E7 = makeSites(UserSonomaSurfaceData::Patches, UserSonomaSurfaceData::ResolverLocations, UserSonomaSurfaceData::PCISite, 0x15E7);
inline constexpr auto Sites_DisplaySRD_Darwin23_1636 = makeSites(UserSonomaSurfaceData::Patches, UserSonomaSurfaceData::ResolverLocations, UserSonomaSurfaceData::PCISite, 0x1636);
inline constexpr auto Sites_DisplaySRD_Darwin23_164C = makeSites(UserSonomaSurfaceData::Patches, UserSonomaSurfaceData::ResolverLocations, UserSonomaSurfaceData::PCISite, 0x164C);
inline constexpr auto Sites_DisplaySRD_Darwin24_1638 = makeSites(UserSequoiaSurfaceData::Patches, UserSequoiaSurfaceData::ResolverLocations, UserSequoiaSurfaceData::PCISite, 0x1638);
inline constexpr auto Sites_DisplaySRD_Darwin24_15D8 = makeSites(UserSequoiaSurfaceData::Patches, UserSequoiaSurfaceData::ResolverLocations, UserSequoiaSurfaceData::PCISite, 0x15D8);
inline constexpr auto Sites_DisplaySRD_Darwin24_15DD = makeSites(UserSequoiaSurfaceData::Patches, UserSequoiaSurfaceData::ResolverLocations, UserSequoiaSurfaceData::PCISite, 0x15DD);
inline constexpr auto Sites_DisplaySRD_Darwin24_15E7 = makeSites(UserSequoiaSurfaceData::Patches, UserSequoiaSurfaceData::ResolverLocations, UserSequoiaSurfaceData::PCISite, 0x15E7);
inline constexpr auto Sites_DisplaySRD_Darwin24_1636 = makeSites(UserSequoiaSurfaceData::Patches, UserSequoiaSurfaceData::ResolverLocations, UserSequoiaSurfaceData::PCISite, 0x1636);
inline constexpr auto Sites_DisplaySRD_Darwin24_164C = makeSites(UserSequoiaSurfaceData::Patches, UserSequoiaSurfaceData::ResolverLocations, UserSequoiaSurfaceData::PCISite, 0x164C);
inline constexpr auto Sites_DisplaySRD_Darwin25 = makeSites(UserSurfaceSyncData::SrdSharedPatches);

inline constexpr FeatureManifest Features[] = {
    {FeatureId::Vcn2Decode, OsDarwin23, 0x15E7, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaVideoData::ResolverImages, 3, UserSonomaVideoData::ResolverFunctions, 19, UserSonomaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin23_15E7.sites, 23},
     "UserSonomaVideoData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::Vcn2Decode, OsDarwin23, 0x1636, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaVideoData::ResolverImages, 3, UserSonomaVideoData::ResolverFunctions, 19, UserSonomaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin23_1636.sites, 23},
     "UserSonomaVideoData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::Vcn2Decode, OsDarwin23, 0x1638, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaVideoData::ResolverImages, 3, UserSonomaVideoData::ResolverFunctions, 19, UserSonomaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin23_1638.sites, 23},
     "UserSonomaVideoData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::Vcn2Decode, OsDarwin23, 0x164C, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaVideoData::ResolverImages, 3, UserSonomaVideoData::ResolverFunctions, 19, UserSonomaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin23_164C.sites, 23},
     "UserSonomaVideoData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::Vcn2Decode, OsDarwin24, 0x15E7, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaVideoData::ResolverImages, 3, UserSequoiaVideoData::ResolverFunctions, 19, UserSequoiaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin24_15E7.sites, 23},
     "UserSequoiaVideoData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::Vcn2Decode, OsDarwin24, 0x1636, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaVideoData::ResolverImages, 3, UserSequoiaVideoData::ResolverFunctions, 19, UserSequoiaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin24_1636.sites, 23},
     "UserSequoiaVideoData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::Vcn2Decode, OsDarwin24, 0x1638, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaVideoData::ResolverImages, 3, UserSequoiaVideoData::ResolverFunctions, 19, UserSequoiaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin24_1638.sites, 23},
     "UserSequoiaVideoData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::Vcn2Decode, OsDarwin24, 0x164C, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaVideoData::ResolverImages, 3, UserSequoiaVideoData::ResolverFunctions, 19, UserSequoiaVideoData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin24_164C.sites, 23},
     "UserSequoiaVideoData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::Vcn2Decode, OsDarwin25, 0x15E7, EvidenceKind::RelocationAwareFullFunction,
     {UserVideoDecodeData::ResolverImages, 3, UserVideoDecodeData::ResolverFunctions, 19, UserVideoDecodeData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin25_15E7.sites, 23},
     "UserVideoDecodeData.hpp", "21FB8708FC8E3765BE8C65D612CDF049"},
    {FeatureId::Vcn2Decode, OsDarwin25, 0x1636, EvidenceKind::RelocationAwareFullFunction,
     {UserVideoDecodeData::ResolverImages, 3, UserVideoDecodeData::ResolverFunctions, 19, UserVideoDecodeData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin25_1636.sites, 23},
     "UserVideoDecodeData.hpp", "21FB8708FC8E3765BE8C65D612CDF049"},
    {FeatureId::Vcn2Decode, OsDarwin25, 0x1638, EvidenceKind::RelocationAwareFullFunction,
     {UserVideoDecodeData::ResolverImages, 3, UserVideoDecodeData::ResolverFunctions, 19, UserVideoDecodeData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin25_1638.sites, 23},
     "UserVideoDecodeData.hpp", "21FB8708FC8E3765BE8C65D612CDF049"},
    {FeatureId::Vcn2Decode, OsDarwin25, 0x164C, EvidenceKind::RelocationAwareFullFunction,
     {UserVideoDecodeData::ResolverImages, 3, UserVideoDecodeData::ResolverFunctions, 19, UserVideoDecodeData::ResolverLocations, 23, Sites_Vcn2Decode_Darwin25_164C.sites, 23},
     "UserVideoDecodeData.hpp", "21FB8708FC8E3765BE8C65D612CDF049"},
    {FeatureId::DisplaySRD, OsDarwin23, 0x1638, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaSurfaceData::ResolverImages, 1, UserSonomaSurfaceData::ResolverFunctions, 3, UserSonomaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin23_1638.sites, 2},
     "UserSonomaSurfaceData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::DisplaySRD, OsDarwin23, 0x15D8, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaSurfaceData::ResolverImages, 1, UserSonomaSurfaceData::ResolverFunctions, 3, UserSonomaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin23_15D8.sites, 2},
     "UserSonomaSurfaceData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::DisplaySRD, OsDarwin23, 0x15DD, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaSurfaceData::ResolverImages, 1, UserSonomaSurfaceData::ResolverFunctions, 3, UserSonomaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin23_15DD.sites, 2},
     "UserSonomaSurfaceData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::DisplaySRD, OsDarwin23, 0x15E7, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaSurfaceData::ResolverImages, 1, UserSonomaSurfaceData::ResolverFunctions, 3, UserSonomaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin23_15E7.sites, 2},
     "UserSonomaSurfaceData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::DisplaySRD, OsDarwin23, 0x1636, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaSurfaceData::ResolverImages, 1, UserSonomaSurfaceData::ResolverFunctions, 3, UserSonomaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin23_1636.sites, 2},
     "UserSonomaSurfaceData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::DisplaySRD, OsDarwin23, 0x164C, EvidenceKind::RelocationAwareFullFunction,
     {UserSonomaSurfaceData::ResolverImages, 1, UserSonomaSurfaceData::ResolverFunctions, 3, UserSonomaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin23_164C.sites, 2},
     "UserSonomaSurfaceData.hpp", "4C1441FD8A543DC2863D49110B946A25"},
    {FeatureId::DisplaySRD, OsDarwin24, 0x1638, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaSurfaceData::ResolverImages, 1, UserSequoiaSurfaceData::ResolverFunctions, 3, UserSequoiaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin24_1638.sites, 2},
     "UserSequoiaSurfaceData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::DisplaySRD, OsDarwin24, 0x15D8, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaSurfaceData::ResolverImages, 1, UserSequoiaSurfaceData::ResolverFunctions, 3, UserSequoiaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin24_15D8.sites, 2},
     "UserSequoiaSurfaceData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::DisplaySRD, OsDarwin24, 0x15DD, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaSurfaceData::ResolverImages, 1, UserSequoiaSurfaceData::ResolverFunctions, 3, UserSequoiaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin24_15DD.sites, 2},
     "UserSequoiaSurfaceData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::DisplaySRD, OsDarwin24, 0x15E7, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaSurfaceData::ResolverImages, 1, UserSequoiaSurfaceData::ResolverFunctions, 3, UserSequoiaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin24_15E7.sites, 2},
     "UserSequoiaSurfaceData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::DisplaySRD, OsDarwin24, 0x1636, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaSurfaceData::ResolverImages, 1, UserSequoiaSurfaceData::ResolverFunctions, 3, UserSequoiaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin24_1636.sites, 2},
     "UserSequoiaSurfaceData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::DisplaySRD, OsDarwin24, 0x164C, EvidenceKind::RelocationAwareFullFunction,
     {UserSequoiaSurfaceData::ResolverImages, 1, UserSequoiaSurfaceData::ResolverFunctions, 3, UserSequoiaSurfaceData::ResolverLocations, 2, Sites_DisplaySRD_Darwin24_164C.sites, 2},
     "UserSequoiaSurfaceData.hpp", "0FAEE1E17A093A16922ED6E1663C715F"},
    {FeatureId::DisplaySRD, OsDarwin25, 0x0000, EvidenceKind::ExactValidatedBuild,
     {nullptr, 0, nullptr, 0, nullptr, 0, Sites_DisplaySRD_Darwin25.sites, 2},
     "UserSurfaceSyncData.hpp", "21FB8708FC8E3765BE8C65D612CDF049"},
    {FeatureId::DisplayMetalTopology, OsDarwin23 | OsDarwin24 | OsDarwin25, 0x0000, EvidenceKind::RelocationAwareFullFunction,
     {MetalTopologyData::ResolverImages, 1, MetalTopologyData::ResolverFunctions, 1, MetalTopologyData::ResolverLocations, 1, nullptr, 0},
     "MetalTopologyOriginal.inc", nullptr},
};
inline constexpr UInt32 FeatureCount = sizeof(Features) / sizeof(Features[0]);
static_assert(FeatureCount <= 64);
static_assert(validAll(Features));

inline constexpr const FeatureManifest* find(FeatureId feature, UInt32 osMask, UInt32 deviceID = 0)
{
    return VPF::find(Features, FeatureCount, feature, osMask, deviceID);
}

}    // namespace ManifestData
}    // namespace VPF
