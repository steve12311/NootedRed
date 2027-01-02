#pragma once

#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <string.h>

namespace UMAProfiles
{
    constexpr bool supports(UInt32 major) { return major >= 23 && major <= 25; }

    inline constexpr char ConfigSymbol[] = "__ZN14IOAccelDevice210get_configEP23IOAccelDeviceConfigData";
    inline constexpr char WiredBudgetSymbol[] = "__ZN22IOGraphicsAccelerator224getMaxWiredSysMemorySizeEv";
    inline constexpr char BasePrepareSymbol[] = "__ZN16IOAccelResource27prepareEv";
    inline constexpr char BaseFallbackSymbol[] = "__ZN16IOAccelResource28fallbackEv";
    inline constexpr char GetStorageSymbol[] = "__ZN16IOAccelResource218getStorageResourceEv";
    inline constexpr char MatchReuseSymbol[] = "__ZN16IOAccelVidMemory13matchForReuseEPvy";

    inline constexpr char TextureMemorySymbol[] = "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator18totalTextureMemoryEv";
    inline constexpr char PopulateConfigSymbol[] =
        "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator19populateAccelConfigEP13IOAccelConfig";
    inline constexpr char BatchMapPrepareSymbol[] =
        "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator21batchMemoryMapPrepareEP16IOAccelMemoryMap";
    inline constexpr char ResourcePrepareSymbol[] = "__ZN31AMDRadeonX5000_AMDAccelResource7prepareEv";
    inline constexpr char ResourceFallbackSymbol[] = "__ZN31AMDRadeonX5000_AMDAccelResource8fallbackEv";
    inline constexpr char AllocPhysicalSymbol[] = "__ZN32AMDRadeonX5000_AMDAccelVidMemory13allocPhysicalEv";
    inline constexpr char TotalFreeMemorySymbol[] = "__ZN26AMDRadeonX5000_AMDHWMemory15totalFreeMemoryEv";
    inline constexpr char AcceleratorVTable[] = "__ZTV43AMDRadeonX5000_AMDVega10GraphicsAccelerator";
    inline constexpr char VidMemoryVTable[] = "__ZTV32AMDRadeonX5000_AMDAccelVidMemory";

    inline constexpr size_t ResourceVTableCount = 4;
    inline constexpr const char* ResourceVTables[ResourceVTableCount]{
        "__ZTV31AMDRadeonX5000_AMDAccelResource",
        "__ZTV36AMDRadeonX5000_AMDAccelResourceAddr1",
        "__ZTV36AMDRadeonX5000_AMDAccelResourceAddr2",
        "__ZTV30AMDRadeonX5000_AMDGFX9Resource",
    };

    inline constexpr size_t DeviceAcceleratorOffset = 0x108;
    inline constexpr size_t AccelDedicatedMemoryOffset = 0xCA8;
    // get_config 只生成低 16 位。Metal 的原生设备标志仍在低 16 位内。
    inline constexpr UInt32 MetalMarker = 1U << 16;
    inline constexpr UInt32 OrphanPoolFlagsMask = 0x30000000U;
    inline constexpr UInt8 ResourceCanFallbackFlag = 0x01;
    inline constexpr UInt8 ResourceWiredFlag = 0x10;
    inline constexpr UInt8 VidMemoryKindFlag = 0x04;
    inline constexpr UInt8 MapVidMemoryFlag = 0x10;

    inline constexpr UInt64 ApertureWindowBytes = 256ULL << 20;
    inline constexpr UInt64 MaxScanoutReserveBytes = 256ULL << 20;

    inline constexpr size_t TextureBudgetOffset = 0x08;
    inline constexpr size_t DedicatedMemoryOffset = 0x10;
    inline constexpr size_t WiredBudgetOffset = 0x20;
    inline constexpr size_t TextureMemorySlot = 0x868;
    inline constexpr size_t WiredBudgetSlot = 0x990;
    inline constexpr size_t VTableHeaderSize = 2 * sizeof(UInt64);
    inline constexpr size_t MaxVTableSlots = 512;
    inline constexpr size_t MethodScanLimit = 0x600;

    // 完整 get_config 函数。掩码只放行直接调用及 RIP 相对常量引用的位移。
    inline constexpr UInt8 ConfigCode[] = {
        0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x53, 0x48, 0x89, 0xF3, 0x49, 0x89,
        0xFE, 0x4C, 0x8B, 0xA7, 0x08, 0x01, 0x00, 0x00, 0x4D, 0x8D, 0xBC, 0x24, 0x90, 0x00, 0x00, 0x00,
        0x4C, 0x89, 0xFF, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x49, 0x8B, 0xBC, 0x24, 0x88, 0x00, 0x00, 0x00,
        0xE8, 0x00, 0x00, 0x00, 0x00, 0x4C, 0x89, 0xFF, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x4C, 0x89, 0xE7,
        0xE8, 0x00, 0x00, 0x00, 0x00, 0x49, 0x8B, 0x04, 0x24, 0x4C, 0x8D, 0x3D, 0x00, 0x00, 0x00, 0x00,
        0x4C, 0x89, 0xE7, 0x4C, 0x89, 0xFE, 0x31, 0xD2, 0xFF, 0x90, 0x50, 0x08, 0x00, 0x00, 0x49, 0x8B,
        0xBE, 0x08, 0x01, 0x00, 0x00, 0x8B, 0x87, 0x90, 0x0C, 0x00, 0x00, 0x0F, 0xB7, 0xC8, 0xC1, 0xE8,
        0x09, 0x25, 0x00, 0x10, 0x00, 0x00, 0x09, 0xC8, 0x89, 0x03, 0x8B, 0x87, 0x98, 0x0C, 0x00, 0x00,
        0x89, 0x43, 0x04, 0x48, 0x8B, 0x87, 0xA8, 0x0C, 0x00, 0x00, 0x48, 0x89, 0x43, DedicatedMemoryOffset, 0x48, 0x8B,
        0x07, 0xFF, 0x90, 0x68, 0x08, 0x00, 0x00, 0x48, 0x89, 0x43, TextureBudgetOffset, 0x49, 0x8B, 0xBE, 0x08, 0x01,
        0x00, 0x00, 0x8B, 0x87, 0x78, 0x01, 0x00, 0x00, 0x89, 0x43, 0x18, 0x48, 0x8B, 0x07, 0xFF, 0x90,
        0x90, 0x09, 0x00, 0x00, 0x48, 0x89, 0x43, WiredBudgetOffset, 0x49, 0x8B, 0xBE, 0x08, 0x01, 0x00, 0x00, 0x48,
        0x8B, 0x07, 0xFF, 0x90, 0x90, 0x0A, 0x00, 0x00, 0x48, 0x89, 0x43, 0x28, 0x4D, 0x8B, 0xB6, 0x08,
        0x01, 0x00, 0x00, 0x49, 0x8B, 0x86, 0x10, 0x0D, 0x00, 0x00, 0x48, 0x89, 0x43, 0x30, 0x41, 0x0F,
        0xB7, 0x86, 0x18, 0x0D, 0x00, 0x00, 0x89, 0x43, 0x38, 0x41, 0x0F, 0xB7, 0x86, 0x1A, 0x0D, 0x00,
        0x00, 0x89, 0x43, 0x3C, 0x49, 0x8B, 0x06, 0x4C, 0x89, 0xF7, 0x4C, 0x89, 0xFE, 0x31, 0xD2, 0xFF,
        0x90, 0x58, 0x08, 0x00, 0x00, 0x4C, 0x89, 0xF7, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x49, 0x8B, 0xBE,
        0x88, 0x00, 0x00, 0x00, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x31, 0xC0, 0x5B, 0x41, 0x5C, 0x41, 0x5E,
        0x41, 0x5F, 0x5D, 0xC3,
    };
    inline constexpr auto ConfigMask = [] {
        struct Mask { UInt8 bytes[sizeof(ConfigCode)]; } mask{};
        for (auto& byte : mask.bytes) { byte = 0xFF; }
        constexpr size_t relocations[]{0x24, 0x31, 0x39, 0x41, 0x4C, 0x109, 0x115};
        for (const auto offset : relocations) {
            for (size_t i = 0; i < 4; ++i) { mask.bytes[offset + i] = 0; }
        }
        return mask;
    }();

    inline constexpr UInt8 WiredBudgetCode[]{
        0x55, 0x48, 0x89, 0xE5, 0x48, 0x8B, 0x87, 0x48, 0x03, 0x00, 0x00, 0x5D, 0xC3,
    };

    inline constexpr UInt8 BatchMapPreparePrologue[]{
        0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x50,
        0x48, 0x89, 0xF3, 0x49, 0x89, 0xFE, 0x48, 0x89, 0xF7,
    };

    inline constexpr UInt8 ResourceMethodPrologue[]{
        0x55, 0x48, 0x89, 0xE5, 0x41, 0x56, 0x53, 0x48, 0x89, 0xFB,
    };

    struct PlacementLayout
    {
        UInt32 configFlags;
        UInt32 resAccelerator;
        UInt32 resFlags0e;
        UInt32 resPrepareCount;
        UInt32 resVidMemory;
        UInt32 memFlags0c;
        UInt32 memResource;
        UInt32 memLength;
        UInt32 vidMemHWMemory;
        UInt32 vidMemAllocated;
        UInt32 mapFlags10;
        UInt32 mapMemory;
    };

    struct Span
    {
        const UInt8* data;
        size_t size;

        static bool find(const UInt8* hay, size_t hayLen, const UInt8* needle, const UInt8* mask, size_t needleLen,
                         size_t& offset)
        {
            if (!hay || !needle || !needleLen || hayLen < needleLen || offset > hayLen - needleLen) { return false; }
            for (size_t i = offset; i <= hayLen - needleLen; ++i) {
                bool ok = true;
                for (size_t j = 0; j < needleLen; ++j) {
                    const UInt8 m = mask ? mask[j] : 0xFF;
                    if ((hay[i + j] & m) != (needle[j] & m)) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    offset = i;
                    return true;
                }
            }
            return false;
        }

        template<size_t N>
        bool startsWith(const UInt8 (&prefix)[N]) const
        {
            return data && size >= N && memcmp(data, prefix, N) == 0;
        }

        // '?' 只放行位移或短跳转立即数，所有提取出的结构体偏移还需跨指令核对。
        template<size_t N>
        const UInt8* match(const char (&pattern)[N]) const
        {
            constexpr size_t Len = N - 1;
            UInt8 bytes[Len]{}, mask[Len]{};
            for (size_t i = 0; i < Len; ++i) {
                mask[i] = pattern[i] == '?' ? 0 : 0xFF;
                bytes[i] = static_cast<UInt8>(pattern[i]) & mask[i];
            }
            size_t first = 0;
            if (!find(data, size, bytes, mask, Len, first)) { return nullptr; }
            size_t second = first + 1;
            return find(data, size, bytes, mask, Len, second) ? nullptr : data + first;
        }

        static Span method(const UInt8* code, size_t available, size_t limit = MethodScanLimit)
        {
            constexpr UInt8 frame[]{0x55, 0x48, 0x89, 0xE5};
            if (!code || available < sizeof(frame)) { return {}; }
            const size_t bound = available < limit ? available : limit;
            const size_t head = bound < 24 ? bound : 24;
            size_t start = 0;
            if (!find(code, head, frame, nullptr, sizeof(frame), start)) { return {}; }
            size_t end = start + sizeof(frame);
            if (find(code, bound, frame, nullptr, sizeof(frame), end)) { return {code, end}; }
            return {code, bound};
        }
    };

    template<typename T>
    inline T readValue(const void* base, size_t offset)
    {
        T value;
        memcpy(&value, static_cast<const UInt8*>(base) + offset, sizeof(value));
        return value;
    }

    inline bool resolvePlacement(Span populate, Span batchMapPrepare, Span amdPrepare, Span amdFallback,
                                 Span allocPhysical, Span totalFreeMemory, Span basePrepare, Span baseFallback,
                                 Span getStorage, Span matchReuse, PlacementLayout& out)
    {
        if (!batchMapPrepare.startsWith(BatchMapPreparePrologue) || !amdPrepare.startsWith(ResourceMethodPrologue)
            || !getStorage.startsWith(ResourceMethodPrologue)) {
            return false;
        }

        const auto* popFlags = populate.match("\x8B\x4B?\x81\xC9\x00\x42\x80\x30\x89\x4B?");
        const auto* batchMap = batchMapPrepare.match("\xF6\x43?\x10\x75?\x48\x8B\x43?");
        const auto* elem = allocPhysical.match(
            "\x48\x83\xBF??\x00\x00\x00\x74?\x45\x31\xE4\xE9??\x00\x00\x49\x89\xFF\x48\x8D\x87??\x00\x00");
        const auto* hwCall = allocPhysical.match("\x49\x8B\xBF??\x00\x00\x48\x8B\x07\xFF\x90\xD8\x01\x00\x00");
        const auto* winLoop = allocPhysical.match(
            "\xFF\x90\xF8\x01\x00\x00\x49\x89\xC6\x49\xC1\xEE\x1C\x45\x85\xF6\x74?\x4C\x8B\x6D?"
            "\x41\xC1\xED\x13\x41\x83\xE5\x01\x49\x8B\x57?\x49\x8B\xBF??\x00\x00");
        const auto* freeMem = totalFreeMemory.match("\x55\x48\x89\xE5\x48\x8B\x7F?\x5D\xE9");
        const auto* prepCnt = basePrepare.match("\x8B\x43?\x85\xC0\x74?\xFF\xC0\x89\x43?");
        const auto* wired = basePrepare.match("\xF6\x43?\x10\x75");
        const auto* fbBlock = basePrepare.match(
            "\x48\x8B\x80??\x00\x00\x48\x85\xC0\x0F\x84??\x00\x00\xF6\x40?\x04\x0F\x84??\x00\x00"
            "\x41\xF6\x46?\x01\x0F\x84??\x00\x00\x48\x8B\x43?\xF6\x80??\x00\x00\x02");
        const auto* amdFbVid = amdFallback.match("\x49\x8B\x86??\x00\x00\x41\x8B\x8E");
        const auto* memRes = baseFallback.match("\x48\x39\x5F?\x75?\x48\xC7\x47?\x00\x00\x00\x00");
        const auto* reuseLen = matchReuse.match("\x48\x39\x57?\x0F\x94\xC0\x5D\xC3");
        if (!popFlags || !batchMap || !elem || !hwCall || !winLoop || !freeMem || !prepCnt || !wired || !fbBlock
            || !amdFbVid || !memRes || !reuseLen || freeMem != totalFreeMemory.data) {
            return false;
        }

        const UInt32 cfgFlags = popFlags[2];
        const UInt32 freeAlloc = freeMem[7];
        const UInt32 mapFlags = batchMap[2];
        const UInt32 mapMem = batchMap[9];
        const UInt32 vidAlloc = readValue<UInt32>(elem, 3);
        const UInt32 vidHw = readValue<UInt32>(hwCall, 3);
        const UInt32 memLen = winLoop[33];
        const UInt32 resCnt = prepCnt[2];
        const UInt32 resFl0e = wired[2];
        const UInt32 resVid = readValue<UInt32>(fbBlock, 3);
        const UInt32 memFl0c = fbBlock[18];
        const UInt32 resAccel = fbBlock[40];
        const UInt32 accelCoalesce = readValue<UInt32>(fbBlock, 43);
        const UInt32 memOwner = memRes[3];

        // x86_64 的 disp8 会符号扩展，单字节偏移必须落在正数范围并满足指针对齐与跨函数一致性。
        if (!cfgFlags || cfgFlags > 0x40 || cfgFlags % sizeof(UInt32) || cfgFlags != popFlags[11]
            || !freeAlloc || freeAlloc > 0x7F || freeAlloc % sizeof(void*)
            || !mapFlags || mapFlags > 0x7F || !mapMem || mapMem <= mapFlags || mapMem > 0x7F
            || mapMem % sizeof(void*)
            || vidAlloc < 0x80 || vidAlloc > 0x400 || vidAlloc % sizeof(void*)
            || vidAlloc != readValue<UInt32>(elem, 24)
            || vidHw < 0x80 || vidHw >= vidAlloc || vidHw % sizeof(void*)
            || vidHw != readValue<UInt32>(winLoop, 37)
            || !memLen || memLen > 0x7F || memLen % sizeof(UInt64) || memLen != reuseLen[3]
            || !memOwner || memOwner >= memLen || memOwner % sizeof(void*) || memOwner != memRes[9]
            || !memFl0c || memFl0c >= memOwner
            || !resFl0e || resFl0e > 0x7F || resFl0e != fbBlock[29]
            || !resAccel || resAccel > 0x7F || resAccel % sizeof(void*) || resAccel <= resFl0e
            || !resCnt || resCnt > 0x7F || resCnt % sizeof(UInt32) || resCnt <= resAccel || resCnt != prepCnt[11]
            || resVid <= resCnt || resVid > 0x200 || resVid % sizeof(void*)
            || resVid != readValue<UInt32>(amdFbVid, 3)
            || accelCoalesce < 0x400 || accelCoalesce >= AccelDedicatedMemoryOffset) {
            return false;
        }

        out = {cfgFlags, resAccel, resFl0e, resCnt, resVid, memFl0c, memOwner, memLen, vidHw, vidAlloc,
               mapFlags, mapMem};
        return true;
    }

    inline UInt64 applyTextureBudget(UInt8* config)
    {
        UInt64 texture, wired;
        memcpy(&texture, config + TextureBudgetOffset, sizeof(texture));
        memcpy(&wired, config + WiredBudgetOffset, sizeof(wired));
        if (!texture || !wired) { return 0; }
        UInt32 flags;
        memcpy(&flags, config, sizeof(flags));
        if (flags >> 16) { return 0; }
        flags |= MetalMarker;
        memcpy(config, &flags, sizeof(flags));
        if (wired > texture) {
            texture = wired;
            memcpy(config + TextureBudgetOffset, &texture, sizeof(texture));
        }
        return texture;
    }

    inline void clearOrphanPoolFlags(UInt8* config, const PlacementLayout& layout)
    {
        UInt32 flags = readValue<UInt32>(config, layout.configFlags);
        flags &= ~OrphanPoolFlagsMask;
        memcpy(config + layout.configFlags, &flags, sizeof(flags));
    }

    inline UInt64 requiredFreeVidMemory(UInt64 dedicatedBytes, UInt64 requestBytes)
    {
        if (!dedicatedBytes || !requestBytes) { return 0; }
        const UInt64 quarter = dedicatedBytes >> 2;
        const UInt64 reserve = quarter < MaxScanoutReserveBytes ? quarter : MaxScanoutReserveBytes;
        const UInt64 withReserve = requestBytes <= ~UInt64{0} - reserve ? reserve + requestBytes : ~UInt64{0};
        const UInt64 windows = (dedicatedBytes - 1) / ApertureWindowBytes + 1;
        const UInt64 windowSafe = requestBytes <= ~UInt64{0} / windows ? windows * requestBytes : ~UInt64{0};
        return withReserve > windowSafe ? withReserve : windowSafe;
    }

    inline bool shouldOverflowToSysMemory(UInt64 dedicatedBytes, UInt64 freeBytes, UInt64 requestBytes)
    {
        const UInt64 required = requiredFreeVidMemory(dedicatedBytes, requestBytes);
        return required != 0 && freeBytes < required;
    }
}
