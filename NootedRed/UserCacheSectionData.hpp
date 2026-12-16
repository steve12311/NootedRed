// 由 tools/build_cache_section_targets.py 生成，不手工编辑。
#pragma once
namespace UserCacheSectionData {
struct Target {
 const char* path; unsigned long long rva; const char* segment; const char* section;
 unsigned long long offset; unsigned command; unsigned index; const char* symbol = nullptr;
};
inline constexpr Target Targets[] = {
    {"/System/Library/Extensions/AMDRadeonVADriver2.bundle/Contents/MacOS/AMDRadeonVADriver2", 0x32EAB9C0ULL, "__DATA", "__common", 0x0ULL, 976, 1},
    {"/System/Library/Extensions/AMDRadeonVADriver2.bundle/Contents/MacOS/AMDRadeonVADriver2", 0x32EAB9C4ULL, "__DATA", "__common", 0x4ULL, 976, 1},
    {"/System/Library/PrivateFrameworks/AppleGVA.framework/Versions/A/AppleGVA", 0x34E2EDE0ULL, "__DATA_CONST", "__cfstring", 0xE0ULL, 1144, 2},
    {"/System/Library/PrivateFrameworks/AppleGVA.framework/Versions/A/AppleGVA", 0x34E2EE00ULL, "__DATA_CONST", "__cfstring", 0x100ULL, 1144, 2},
    {"/System/Library/PrivateFrameworks/AppleGVA.framework/Versions/A/AppleGVA", 0x34E2EE20ULL, "__DATA_CONST", "__cfstring", 0x120ULL, 1144, 2},
    {"/System/Library/PrivateFrameworks/AppleGVA.framework/Versions/A/AppleGVA", 0x34E2EE40ULL, "__DATA_CONST", "__cfstring", 0x140ULL, 1144, 2},
    {"/System/Library/PrivateFrameworks/AppleGVA.framework/Versions/A/AppleGVA", 0x36E9DB90ULL, "__DATA", "__common", 0x0ULL, 1856, 3},
    {"/usr/lib/system/libsystem_c.dylib", 0x40AA11D0ULL, "__DATA_DIRTY", "__common", 0x60ULL, 1368, 2},
};
}
