// 由 tools/vpf/build_gl_evidence.py --fixtures --write 生成，不手工编辑。
// 只记录参考页/补丁块证据；运行时仍由 UserOpenGLResolver 动态核验。
#pragma once
#include <UserOpenGLData.hpp>

namespace VPF
{
namespace GLManifestData
{

struct PageEvidence
{
    UInt32 major, deviceID, kind, blockSize;
    UInt64 pageFileOffset, blockOffsetInPage;
    UInt32 functionIndex, instructionOffset;
    UInt64 pageDigest, originalDigest, patchedDigest;
    const char* source;
    const char* build;
    const char* sourceSHA;
};

inline constexpr PageEvidence Evidence[] = {
    {23, 0x15D8, 0, 281,
     0xE000ULL, 0xAEBULL, 0, 0x10F,
     0x0DE6DDC98D7A4A92ULL, 0x63DC72C2CB8463BDULL, 0x68D1A9E74081FCB9ULL,
     "opengl-compat.json", "Sonoma", "f2efc174a9ef5270abe2b06ffa841ee0970ee9c8"},
    {23, 0x15DD, 0, 281,
     0xE000ULL, 0xAEBULL, 0, 0x10F,
     0x0DE6DDC98D7A4A92ULL, 0x63DC72C2CB8463BDULL, 0xF6BD04053E46BFA0ULL,
     "opengl-compat.json", "Sonoma", "f2efc174a9ef5270abe2b06ffa841ee0970ee9c8"},
    {23, 0x15E7, 0, 281,
     0xE000ULL, 0xAEBULL, 0, 0x10F,
     0x0DE6DDC98D7A4A92ULL, 0x63DC72C2CB8463BDULL, 0xB1191E302BFC45E2ULL,
     "opengl-compat.json", "Sonoma", "f2efc174a9ef5270abe2b06ffa841ee0970ee9c8"},
    {23, 0x1636, 0, 281,
     0xE000ULL, 0xAEBULL, 0, 0x10F,
     0x0DE6DDC98D7A4A92ULL, 0x63DC72C2CB8463BDULL, 0xCFFC680AF8592282ULL,
     "opengl-compat.json", "Sonoma", "f2efc174a9ef5270abe2b06ffa841ee0970ee9c8"},
    {23, 0x1638, 0, 281,
     0xE000ULL, 0xAEBULL, 0, 0x10F,
     0x0DE6DDC98D7A4A92ULL, 0x63DC72C2CB8463BDULL, 0x76472DE79053DD88ULL,
     "opengl-compat.json", "Sonoma", "f2efc174a9ef5270abe2b06ffa841ee0970ee9c8"},
    {23, 0x164C, 0, 281,
     0xE000ULL, 0xAEBULL, 0, 0x10F,
     0x0DE6DDC98D7A4A92ULL, 0x63DC72C2CB8463BDULL, 0xC0BF77774BD56D6CULL,
     "opengl-compat.json", "Sonoma", "f2efc174a9ef5270abe2b06ffa841ee0970ee9c8"},
    {24, 0x15D8, 0, 281,
     0xE000ULL, 0x4FULL, 0, 0x10F,
     0xE18DB215D6994568ULL, 0x63DC72C2CB8463BDULL, 0x68D1A9E74081FCB9ULL,
     "opengl-compat.json", "Sequoia", "6fff1c4afd698404d3dfd79988810e8e07c5f2ec"},
    {24, 0x15DD, 0, 281,
     0xE000ULL, 0x4FULL, 0, 0x10F,
     0xE18DB215D6994568ULL, 0x63DC72C2CB8463BDULL, 0xF6BD04053E46BFA0ULL,
     "opengl-compat.json", "Sequoia", "6fff1c4afd698404d3dfd79988810e8e07c5f2ec"},
    {24, 0x15E7, 0, 281,
     0xE000ULL, 0x4FULL, 0, 0x10F,
     0xE18DB215D6994568ULL, 0x63DC72C2CB8463BDULL, 0xB1191E302BFC45E2ULL,
     "opengl-compat.json", "Sequoia", "6fff1c4afd698404d3dfd79988810e8e07c5f2ec"},
    {24, 0x1636, 0, 281,
     0xE000ULL, 0x4FULL, 0, 0x10F,
     0xE18DB215D6994568ULL, 0x63DC72C2CB8463BDULL, 0xCFFC680AF8592282ULL,
     "opengl-compat.json", "Sequoia", "6fff1c4afd698404d3dfd79988810e8e07c5f2ec"},
    {24, 0x1638, 0, 281,
     0xE000ULL, 0x4FULL, 0, 0x10F,
     0xE18DB215D6994568ULL, 0x63DC72C2CB8463BDULL, 0x76472DE79053DD88ULL,
     "opengl-compat.json", "Sequoia", "6fff1c4afd698404d3dfd79988810e8e07c5f2ec"},
    {24, 0x164C, 0, 281,
     0xE000ULL, 0x4FULL, 0, 0x10F,
     0xE18DB215D6994568ULL, 0x63DC72C2CB8463BDULL, 0xC0BF77774BD56D6CULL,
     "opengl-compat.json", "Sequoia", "6fff1c4afd698404d3dfd79988810e8e07c5f2ec"},
    {25, 0x15D8, 0, 281,
     0xE000ULL, 0x8FULL, 0, 0x10F,
     0xCE46718D4208D1A0ULL, 0x63DC72C2CB8463BDULL, 0x68D1A9E74081FCB9ULL,
     "opengl-compat.json", "Tahoe", "fcd82095bbe66b916177bdefa6a711c9716666af"},
    {25, 0x15DD, 0, 281,
     0xE000ULL, 0x8FULL, 0, 0x10F,
     0xCE46718D4208D1A0ULL, 0x63DC72C2CB8463BDULL, 0xF6BD04053E46BFA0ULL,
     "opengl-compat.json", "Tahoe", "fcd82095bbe66b916177bdefa6a711c9716666af"},
    {25, 0x15E7, 0, 281,
     0xE000ULL, 0x8FULL, 0, 0x10F,
     0xCE46718D4208D1A0ULL, 0x63DC72C2CB8463BDULL, 0xB1191E302BFC45E2ULL,
     "opengl-compat.json", "Tahoe", "fcd82095bbe66b916177bdefa6a711c9716666af"},
    {25, 0x1636, 0, 281,
     0xE000ULL, 0x8FULL, 0, 0x10F,
     0xCE46718D4208D1A0ULL, 0x63DC72C2CB8463BDULL, 0xCFFC680AF8592282ULL,
     "opengl-compat.json", "Tahoe", "fcd82095bbe66b916177bdefa6a711c9716666af"},
    {25, 0x1638, 0, 281,
     0xE000ULL, 0x8FULL, 0, 0x10F,
     0xCE46718D4208D1A0ULL, 0x63DC72C2CB8463BDULL, 0x76472DE79053DD88ULL,
     "opengl-compat.json", "Tahoe", "fcd82095bbe66b916177bdefa6a711c9716666af"},
    {25, 0x164C, 0, 281,
     0xE000ULL, 0x8FULL, 0, 0x10F,
     0xCE46718D4208D1A0ULL, 0x63DC72C2CB8463BDULL, 0xC0BF77774BD56D6CULL,
     "opengl-compat.json", "Tahoe", "fcd82095bbe66b916177bdefa6a711c9716666af"},
};
inline constexpr UInt32 EvidenceCount = sizeof(Evidence) / sizeof(Evidence[0]);
static_assert(EvidenceCount == 18);

constexpr const PageEvidence* find(const UInt32 major, const UInt32 deviceID, const UInt32 kind)
{
    for (UInt32 i = 0; i < EvidenceCount; ++i) {
        const auto& entry = Evidence[i];
        if (entry.major == major && entry.deviceID == deviceID && entry.kind == kind) { return &entry; }
    }
    return nullptr;
}

// 只对补丁块计算；rel32 字段按 0 处理，避免文件地址变化影响证据摘要。
inline UInt64 digest(const UInt8* bytes, const UInt32 size, const UserCacheResolver::Reference* refs,
                     const UInt32 count, const UInt32 start)
{
    UInt64 value = 14695981039346656037ULL;
    for (UInt32 i = 0; i < size; ++i) {
        UInt8 byte = bytes[i];
        if (UserCacheResolver::skipped(start + i, refs, count)) { byte = 0; }
        value ^= byte;
        value *= 1099511628211ULL;
    }
    return value;
}

}    // namespace GLManifestData
}    // namespace VPF
