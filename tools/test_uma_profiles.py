"""核验 UMA 预算字段和可选的真实驱动 ABI。"""

import argparse
from pathlib import Path
import subprocess
import tempfile

from metal_cache import macho


ROOT = Path(__file__).resolve().parents[1]
CONFIG = "__ZN14IOAccelDevice210get_configEP23IOAccelDeviceConfigData"
WIRED = "__ZN22IOGraphicsAccelerator224getMaxWiredSysMemorySizeEv"
BASE_PREPARE = "__ZN16IOAccelResource27prepareEv"
BASE_FALLBACK = "__ZN16IOAccelResource28fallbackEv"
GET_STORAGE = "__ZN16IOAccelResource218getStorageResourceEv"
MATCH_REUSE = "__ZN16IOAccelVidMemory13matchForReuseEPvy"

TEXTURE = "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator18totalTextureMemoryEv"
POPULATE = "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator19populateAccelConfigEP13IOAccelConfig"
BATCH_MAP = "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator21batchMemoryMapPrepareEP16IOAccelMemoryMap"
RES_PREPARE = "__ZN31AMDRadeonX5000_AMDAccelResource7prepareEv"
RES_FALLBACK = "__ZN31AMDRadeonX5000_AMDAccelResource8fallbackEv"
ALLOC_PHYS = "__ZN32AMDRadeonX5000_AMDAccelVidMemory13allocPhysicalEv"
TOTAL_FREE = "__ZN26AMDRadeonX5000_AMDHWMemory15totalFreeMemoryEv"
TABLE = "__ZTV43AMDRadeonX5000_AMDVega10GraphicsAccelerator"
VID_TABLE = "__ZTV32AMDRadeonX5000_AMDAccelVidMemory"
RES_TABLES = (
    "__ZTV31AMDRadeonX5000_AMDAccelResource",
    "__ZTV36AMDRadeonX5000_AMDAccelResourceAddr1",
    "__ZTV36AMDRadeonX5000_AMDAccelResourceAddr2",
    "__ZTV30AMDRadeonX5000_AMDGFX9Resource",
)


def driver_info(path):
    data = path.read_bytes()
    segments, _, _ = macho(lambda offset, size: data[offset:offset + size], 0)
    symbols = {}
    ordered = []
    for line in subprocess.check_output(["nm", "-nm", str(path)], text=True, timeout=60).splitlines():
        fields = line.split()
        if len(fields) >= 3 and all(ch in "0123456789abcdef" for ch in fields[0]):
            address = int(fields[0], 16)
            symbols[fields[-1]] = address
            ordered.append(address)
    ordered.sort()
    return data, segments, symbols, ordered


def slice_at(data, segments, address, length):
    offset = next(offset + address - start for _, start, _, offset, size in segments
                  if start <= address and address + length <= start + size)
    return data[offset:offset + length]


def method_slice(data, segments, ordered, address, limit=0x600):
    higher = [item for item in ordered if item > address]
    length = min(limit, (higher[0] - address) if higher else limit)
    return slice_at(data, segments, address, length)


def vtable_slice(data, segments, address, max_slots=512):
    offset = next(offset + address - start for _, start, _, offset, size in segments
                  if start <= address < start + size)
    # Copy header (2 slots) + body up to terminating zero slot.
    end = offset + 16
    for _ in range(max_slots):
        slot = int.from_bytes(data[end:end + 8], "little")
        end += 8
        if slot == 0:
            return data[offset:end]
    raise AssertionError("unterminated vtable")


def hex_bytes(data):
    return ",".join(str(byte) for byte in data)


POLICY = r'''
static void checkPolicy()
{
    using namespace UMAProfiles;
    assert(!supports(22) && supports(23) && supports(24) && supports(25) && !supports(26));
    constexpr UInt64 MiB = 1ULL << 20;
    constexpr UInt64 GiB = 1ULL << 30;
    constexpr UInt64 nativeBits = 0x0011163800004300;
    constexpr UInt64 umaBits = nativeBits | MetalMarker;
    UInt64 result[8]{nativeBits, 4 * GiB - 64 * MiB, 4 * GiB, 2, 11 * GiB, 3, 4, 5};
    auto* bytes = reinterpret_cast<UInt8*>(result);
    assert(applyTextureBudget(bytes) == 11 * GiB);
    assert(result[0] == umaBits && result[1] == 11 * GiB && result[2] == 4 * GiB && result[3] == 2);
    assert(result[4] == 11 * GiB && result[5] == 3 && result[6] == 4 && result[7] == 5);
    assert(!applyTextureBudget(bytes));
    result[0] = nativeBits;
    result[4] = GiB;
    assert(applyTextureBudget(bytes) == 11 * GiB && result[0] == umaBits && result[1] == 11 * GiB);
    result[0] = nativeBits;
    result[4] = 0;
    assert(!applyTextureBudget(bytes) && result[1] == 11 * GiB);
    result[1] = 0;
    result[4] = 11 * GiB;
    assert(!applyTextureBudget(bytes) && result[0] == nativeBits && result[1] == 0 && result[2] == 4 * GiB);

    // 2 GiB BIOS 预留（8 个 256 MiB 窗口，256 MiB 扫描输出保留垫）的分层水位核对。
    assert(requiredFreeVidMemory(0, 64 * MiB) == 0);
    assert(requiredFreeVidMemory(2 * GiB, 0) == 0);
    assert(!shouldOverflowToSysMemory(2 * GiB, 0, 0));
    assert(requiredFreeVidMemory(2 * GiB, 4 * MiB) == 260 * MiB);
    assert(!shouldOverflowToSysMemory(2 * GiB, 260 * MiB, 4 * MiB));
    assert(shouldOverflowToSysMemory(2 * GiB, 260 * MiB - 1, 4 * MiB));
    // 68.0625 MiB (71368704 B) 4K 渲染目标：max(256 MiB + S, 8 * S) = 8 * S = 570949632 B。
    constexpr UInt64 rt4k = 71368704ULL;
    assert(requiredFreeVidMemory(2 * GiB, rt4k) == 8 * rt4k);
    assert(!shouldOverflowToSysMemory(2 * GiB, 8 * rt4k, rt4k));
    assert(shouldOverflowToSysMemory(2 * GiB, 8 * rt4k - 1, rt4k));
    // 512 MiB 小预留：扫描输出保留垫自动收敛到 1/4（128 MiB），窗口数 2。
    assert(requiredFreeVidMemory(512 * MiB, 16 * MiB) == 144 * MiB);
    // 1.5 GiB 单块大缓冲直接分流至 GART，避免挤占 2 GiB 预留区。
    assert(shouldOverflowToSysMemory(2 * GiB, 1966 * MiB, 1536 * MiB));
    assert(shouldOverflowToSysMemory(2 * GiB, 2 * GiB, ~UInt64{0}));

    REAL_IMAGES
    puts("PASS: UMA dynamic ABI match, orphan pool policy and tiered placement watermarks");
}
'''

KEXT_STUBS = r'''
#pragma once
#include <IOKit/IOTypes.h>
#include <cassert>
#include <cstring>
#include <map>
#include <string>
using mach_vm_address_t = uintptr_t;
using IOReturn = int;
using kern_return_t = int;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr kern_return_t KERN_SUCCESS = 0;
#define FunctionCast(function, address) reinterpret_cast<decltype(&function)>(address)
static bool bootArgument;
static bool allowKernelWrite = true;
static UInt32 kernelMajor = 25;
static UInt32 pciDevice = 0x1638;
static bool checkKernelArgument(const char* name) { return bootArgument && !strcmp(name, "-NRedUMA"); }
struct Version { UInt32 major() const { return kernelMajor; } };
static Version currentKernelVersion() { return {}; }
struct MachInfo {
    static kern_return_t setKernelWriting(bool, int) { return allowKernelWrite ? KERN_SUCCESS : 1; }
};
struct KernelPatcher {
    static inline int kernelWriteLock = 0;
    struct KextInfo {
        static constexpr size_t Unloaded = 0;
        const char* name;
        const char** path;
        int paths;
        struct { bool loaded; } flags;
        struct {} state;
        size_t loadIndex;
    };
    struct RouteRequest {
        const char* symbol;
        mach_vm_address_t to;
        mach_vm_address_t& original;
        mach_vm_address_t from{};
        template<typename T>
        RouteRequest(const char* sym, T fn, mach_vm_address_t& org)
            : symbol(sym), to(reinterpret_cast<mach_vm_address_t>(fn)), original(org) {}
    };
    std::map<std::string, mach_vm_address_t> symbols;
    bool routeConfigResult = true;
    bool routeBatchResult = true;
    unsigned attempts = 0;
    void clearError() {}
    mach_vm_address_t solveSymbol(size_t, const char* name, mach_vm_address_t, size_t) { return symbols[name]; }
    bool routeMultipleLong(size_t, RouteRequest*, size_t, mach_vm_address_t, size_t);
    static bool findPattern(const void* pattern, const void* mask, size_t length, const void* data, size_t size,
                            size_t* offset) {
        if (!length || size < length || *offset > size - length) { return false; }
        const auto* expected = static_cast<const UInt8*>(pattern);
        const auto* flags = static_cast<const UInt8*>(mask);
        const auto* bytes = static_cast<const UInt8*>(data);
        for (size_t pos = *offset; pos <= size - length; ++pos) {
            bool ok = true;
            for (size_t i = 0; i < length; ++i) {
                if ((bytes[pos + i] & (flags ? flags[i] : 0xFF)) != expected[i]) { ok = false; break; }
            }
            if (ok) { *offset = pos; return true; }
        }
        return false;
    }
};
namespace PenguinWizardry {
    struct PatternSolveRequest {
        const char* symbol;
        mach_vm_address_t& address;
        bool solve(KernelPatcher& patcher, size_t id, mach_vm_address_t start, size_t size) {
            address = patcher.solveSymbol(id, symbol, start, size);
            return address != 0;
        }
    };
}
static KernelPatcher::KextInfo kextRadeonX5000{"AMD", nullptr, 0, {false}, {}, 1};
static struct Lilu { void onKextLoadForce(KernelPatcher::KextInfo* info) { info->loadIndex = 2; } } lilu;
struct IOService {
    mach_vm_address_t table = 0;
    IOService* provider = nullptr;
    UInt64 budget = 0;
    bool inactive = false;
    UInt8 extra[0xD00]{};
    IOService* getProvider() const { return provider; }
    bool isInactive() const { return inactive; }
    void setProperty(const char* key, UInt64 value, int bits) {
        assert(!strcmp(key, "NRedUMATextureBudgetBytes") && bits == 64);
        budget = value;
    }
};
struct ASICProfile { static bool find(UInt32 id) { return id == 0x1638; } };
struct NRed {
    IOService igpu{};
    UInt32 umaState = 0;
    static NRed& singleton() { static NRed value; return value; }
    UInt32 getDeviceID() const { return pciDevice; }
    bool ownsIGPU(const IOService* provider) const { return provider == &igpu; }
    void setProp32(const char* key, UInt32 value) {
        assert(!strcmp(key, "NRedUMAState"));
        umaState = value;
    }
};
'''

ROUTING = r'''
#include <UMA.cpp>
#include <cstdio>

static unsigned configCalls, populateCalls, batchCalls, prepareCalls, fallbackCalls;
static IOReturn originalResult;
static UInt64 mockFreeVRAM;
static void* mockStorageOverride;
static void* lastFallbackTarget;
static IOReturn (*routedConfig)(const void*, UInt8*);
static bool (*routedBatch)(IOService*, void*);
static void checkPolicy();

static IOReturn nativeConfig(const void*, UInt8* output) {
    ++configCalls;
    constexpr UInt64 data[]{1, 4000, 4096, 4, 11264, 5, 6, 7};
    if (output) { memcpy(output, data, sizeof(data)); }
    return originalResult;
}

bool KernelPatcher::routeMultipleLong(size_t id, RouteRequest* route, size_t count, mach_vm_address_t, size_t) {
    assert(count == 1 && !route->symbol);
    ++attempts;
    if (id == 1) {
        assert(route->from == symbols[UMAProfiles::BatchMapPrepareSymbol]);
        if (!routeBatchResult) { return false; }
        routedBatch = reinterpret_cast<decltype(routedBatch)>(route->to);
        return true;
    }
    assert(id == 2 && route->from == symbols[UMAProfiles::ConfigSymbol]);
    if (!routeConfigResult) { return false; }
    route->original = reinterpret_cast<mach_vm_address_t>(&nativeConfig);
    routedConfig = reinterpret_cast<decltype(routedConfig)>(route->to);
    return true;
}

extern "C" void stubPopulate(IOService*, UInt8* cfg) {
    ++populateCalls;
    UInt32 flags = 0x30844300U;
    memcpy(cfg + 0x08, &flags, sizeof(flags));
}

extern "C" bool stubBatchPrepare(IOService*, void*) {
    ++batchCalls;
    return true;
}

extern "C" bool stubResPrepare(void*) {
    ++prepareCalls;
    return true;
}

extern "C" bool stubResFallback(void* storage) {
    ++fallbackCalls;
    lastFallbackTarget = storage;
    // 模拟回退后 0x88 指向 SysMemory（清除 VidMemory 标志位 0x04）。
    auto* mem = UMAProfiles::readValue<UInt8*>(storage, 0x88);
    if (mem) { mem[0x0C] &= ~UMAProfiles::VidMemoryKindFlag; }
    return true;
}

extern "C" void* stubGetStorage(void* res) {
    return mockStorageOverride ? mockStorageOverride : res;
}

extern "C" UInt64 stubTotalFree(const void*) {
    return mockFreeVRAM;
}

static void header(UInt8* bytes, UInt8 identity) {
    const UInt32 words[]{0xFEEDFACF, 0x01000007, 0, 0xB, 1, 24, 0, 0, 0x1B, 24};
    memcpy(bytes, words, sizeof(words));
    memset(bytes + sizeof(words), identity, 16);
}

template<size_t N>
static mach_vm_address_t placeMethod(UInt8* base, size_t& cursor, const UInt8 (&body)[N]) {
    const size_t start = (cursor + 15) & ~size_t{15};
    memcpy(base + start, body, N);
    // 放置下一函数栈帧序言，以精确界定 method() 扫描窗口。
    constexpr UInt8 boundary[]{0x55, 0x48, 0x89, 0xE5, 0x5D, 0xC3};
    memcpy(base + start + N, boundary, sizeof(boundary));
    cursor = start + N + sizeof(boundary);
    return reinterpret_cast<mach_vm_address_t>(base + start);
}

int main(int argc, char** argv) {
    assert(argc == 2);
    using namespace UMAProfiles;
    const std::string scenario = argv[1];
    if (scenario == "policy") { checkPolicy(); return 0; }
    bootArgument = scenario != "off";
    allowKernelWrite = scenario != "write_protect";
    if (scenario == "os") { kernelMajor = 26; }
    if (scenario == "device") { pciDevice = 0xFFFF; }
    UMA::init();

    alignas(16) UInt8 amd[16384]{}, io[8192]{};
    header(amd, 0x01);
    header(io, scenario == "relocated" ? 0xEF : 0x10);

    // 构造 IOAcceleratorFamily2 方法映像。
    size_t ioCursor = scenario == "relocated" ? 1024 : 256;
    UInt8* config = io + ioCursor;
    memcpy(config, ConfigCode, sizeof(ConfigCode));
    ioCursor += sizeof(ConfigCode) + 16;
    if (scenario == "relocated") { config[0x24] = 0xA9; config[0x118] = 0x65; }
    if (scenario == "abi") { ++config[0x9A]; }
    if (scenario == "return") { ++config[sizeof(ConfigCode) - 1]; }

    const auto wiredBudget = placeMethod(io, ioCursor, WiredBudgetCode);
    const UInt8 basePrepBytes[]{
        0x55, 0x48, 0x89, 0xE5, 0x41, 0x56, 0x53,
        0x8B, 0x43, 0x28, 0x85, 0xC0, 0x74, 0x05, 0xFF, 0xC0, 0x89, 0x43, 0x28,
        0xF6, 0x43, 0x0E, 0x10, 0x75, 0x04,
        0x48, 0x8B, 0x80, 0x88, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x0F, 0x84, 0x10, 0x00, 0x00, 0x00,
        0xF6, 0x40, 0x0C, 0x04, 0x0F, 0x84, 0x10, 0x00, 0x00, 0x00,
        0x41, 0xF6, 0x46, static_cast<UInt8>(scenario == "placement_abi" ? 0x0F : 0x0E), 0x01,
        0x0F, 0x84, 0x10, 0x00, 0x00, 0x00,
        0x48, 0x8B, 0x43, 0x18, 0xF6, 0x80, 0x79, 0x0C, 0x00, 0x00, 0x02,
        0x5B, 0x41, 0x5E, 0x5D, 0xC3,
    };
    const UInt8 baseFbBytes[]{
        0x55, 0x48, 0x89, 0xE5,
        0x48, 0x39, 0x5F, 0x38, 0x75, 0x08, 0x48, 0xC7, 0x47, 0x38, 0x00, 0x00, 0x00, 0x00,
        0x5D, 0xC3,
    };
    const UInt8 getStorageBytes[]{0x55, 0x48, 0x89, 0xE5, 0x41, 0x56, 0x53, 0x48, 0x89, 0xFB, 0x5B, 0x41, 0x5E, 0x5D, 0xC3};
    const UInt8 matchReuseBytes[]{0x55, 0x48, 0x89, 0xE5, 0x48, 0x39, 0x57, 0x40, 0x0F, 0x94, 0xC0, 0x5D, 0xC3};
    const auto basePrepAddr = placeMethod(io, ioCursor, basePrepBytes);
    const auto baseFbAddr = placeMethod(io, ioCursor, baseFbBytes);
    const auto getStorageAddr = placeMethod(io, ioCursor, getStorageBytes);
    const auto matchReuseAddr = placeMethod(io, ioCursor, matchReuseBytes);

    // 构造 AMDRadeonX5000 方法映像与虚表。
    size_t amdCursor = 128;
    const UInt8 textureBytes[]{0x55, 0x48, 0x89, 0xE5, 0x5D, 0xC3};
    const UInt8 populateBytes[]{
        0x48, 0x85, 0xF6, 0x0F, 0x84, 0x10, 0x00, 0x00, 0x00,
        0x55, 0x48, 0x89, 0xE5,
        0x8B, 0x4B, 0x08, 0x81, 0xC9, 0x00, 0x42, 0x80, 0x30, 0x89, 0x4B, 0x08,
        0x5D, 0xC3,
    };
    const UInt8 batchBytes[]{
        0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x50,
        0x48, 0x89, 0xF3, 0x49, 0x89, 0xFE, 0x48, 0x89, 0xF7,
        0xF6, 0x43, 0x10, 0x10, 0x75, 0x04, 0x48, 0x8B, 0x43, 0x18,
        0x58, 0x5B, 0x41, 0x5E, 0x41, 0x5F, 0x5D, 0xC3,
    };
    const UInt8 amdPrepBytes[]{0x55, 0x48, 0x89, 0xE5, 0x41, 0x56, 0x53, 0x48, 0x89, 0xFB, 0x5B, 0x41, 0x5E, 0x5D, 0xC3};
    const UInt8 amdFbBytes[]{
        0x55, 0x48, 0x89, 0xE5,
        0x49, 0x8B, 0x86, 0x88, 0x00, 0x00, 0x00, 0x41, 0x8B, 0x8E, 0x18, 0x02, 0x00, 0x00,
        0x5D, 0xC3,
    };
    const UInt8 allocPhysBytes[]{
        0x55, 0x48, 0x89, 0xE5,
        0x48, 0x83, 0xBF, 0x18, 0x01, 0x00, 0x00, 0x00, 0x74, 0x08, 0x45, 0x31, 0xE4, 0xE9, 0x20, 0x00, 0x00, 0x00,
        0x49, 0x89, 0xFF, 0x48, 0x8D, 0x87, 0x18, 0x01, 0x00, 0x00,
        0x49, 0x8B, 0xBF, 0x10, 0x01, 0x00, 0x00, 0x48, 0x8B, 0x07, 0xFF, 0x90, 0xD8, 0x01, 0x00, 0x00,
        0xFF, 0x90, 0xF8, 0x01, 0x00, 0x00, 0x49, 0x89, 0xC6, 0x49, 0xC1, 0xEE, 0x1C, 0x45, 0x85, 0xF6,
        0x74, 0x10, 0x4C, 0x8B, 0x6D, 0xC8, 0x41, 0xC1, 0xED, 0x13, 0x41, 0x83, 0xE5, 0x01,
        0x49, 0x8B, 0x57, 0x40, 0x49, 0x8B, 0xBF, 0x10, 0x01, 0x00, 0x00,
        0x5D, 0xC3,
    };
    const UInt8 totalFreeBytes[]{0x55, 0x48, 0x89, 0xE5, 0x48, 0x8B, 0x7F, 0x68, 0x5D, 0xE9, 0x00, 0x00, 0x00, 0x00};

    const auto amdBudget = placeMethod(amd, amdCursor, textureBytes);
    const auto populateAddr = placeMethod(amd, amdCursor, populateBytes);
    const auto batchAddr = placeMethod(amd, amdCursor, batchBytes);
    const auto amdPrepAddr = placeMethod(amd, amdCursor, amdPrepBytes);
    const auto amdFbAddr = placeMethod(amd, amdCursor, amdFbBytes);
    const auto allocPhysAddr = placeMethod(amd, amdCursor, allocPhysBytes);
    const auto totalFreeAddr = placeMethod(amd, amdCursor, totalFreeBytes);

    const auto amdAddress = reinterpret_cast<mach_vm_address_t>(amd);
    const auto ioAddress = reinterpret_cast<mach_vm_address_t>(io);

    // 布置 Vega10 加速器虚表（带非零填充槽及 0 终止符）。
    const size_t accelTableOff = 4096;
    const mach_vm_address_t table = amdAddress + accelTableOff + VTableHeaderSize;
    const mach_vm_address_t filler = amdBudget + 1;
    for (size_t off = 0; off <= 0x9B0; off += sizeof(mach_vm_address_t)) {
        memcpy(amd + accelTableOff + VTableHeaderSize + off, &filler, sizeof(filler));
    }
    const auto wiredTarget = scenario == "slot" ? wiredBudget + 1 : wiredBudget;
    memcpy(amd + accelTableOff + VTableHeaderSize + TextureMemorySlot, &amdBudget, sizeof(amdBudget));
    memcpy(amd + accelTableOff + VTableHeaderSize + WiredBudgetSlot, &wiredTarget, sizeof(wiredTarget));
    memcpy(amd + accelTableOff + VTableHeaderSize + 0x9B0, &populateAddr, sizeof(populateAddr));

    // 布置 VidMemory 虚表与 4 张 AMDAccelResource 派生类虚表。
    const size_t vidTableOff = 8192;
    memcpy(amd + vidTableOff + VTableHeaderSize, &filler, sizeof(filler));
    const mach_vm_address_t vidTableSym = amdAddress + vidTableOff;

    mach_vm_address_t resTableSyms[ResourceVTableCount]{};
    for (size_t i = 0; i < ResourceVTableCount; ++i) {
        const size_t baseOff = 9216 + i * 1024;
        for (size_t off = 0; off <= 0x1B0; off += sizeof(mach_vm_address_t)) {
            memcpy(amd + baseOff + VTableHeaderSize + off, &filler, sizeof(filler));
        }
        const size_t prepOff = (scenario == "res_slot_mismatch" && i == 3) ? 0x178 : 0x170;
        memcpy(amd + baseOff + VTableHeaderSize + prepOff, &amdPrepAddr, sizeof(amdPrepAddr));
        memcpy(amd + baseOff + VTableHeaderSize + 0x1A0, &amdFbAddr, sizeof(amdFbAddr));
        resTableSyms[i] = amdAddress + baseOff;
    }

    KernelPatcher patcher;
    patcher.routeConfigResult = scenario != "route";
    patcher.routeBatchResult = scenario != "route_batch";
    patcher.symbols = {
        {ConfigSymbol, reinterpret_cast<mach_vm_address_t>(config)},
        {WiredBudgetSymbol, wiredBudget},
        {BasePrepareSymbol, basePrepAddr},
        {BaseFallbackSymbol, baseFbAddr},
        {GetStorageSymbol, getStorageAddr},
        {MatchReuseSymbol, matchReuseAddr},
        {TextureMemorySymbol, amdBudget},
        {PopulateConfigSymbol, populateAddr},
        {BatchMapPrepareSymbol, batchAddr},
        {ResourcePrepareSymbol, amdPrepAddr},
        {ResourceFallbackSymbol, amdFbAddr},
        {AllocPhysicalSymbol, allocPhysAddr},
        {TotalFreeMemorySymbol, totalFreeAddr},
        {AcceleratorVTable, table - VTableHeaderSize},
        {VidMemoryVTable, vidTableSym},
    };
    for (size_t i = 0; i < ResourceVTableCount; ++i) {
        patcher.symbols[ResourceVTables[i]] = resTableSyms[i];
    }
    if (scenario == "missing") { patcher.symbols.erase(ConfigSymbol); }
    const auto ioSize = scenario == "truncated" ? size_t(config - io) + sizeof(ConfigCode) - 1 : sizeof(io);
    if (scenario == "reverse") {
        UMA::processKext(patcher, 1, amdAddress, sizeof(amd));
        assert(patcher.attempts == 0);
        UMA::processKext(patcher, 2, ioAddress, ioSize);
    } else {
        UMA::processKext(patcher, 2, ioAddress, ioSize);
        assert(patcher.attempts == 0);
        UMA::processKext(patcher, 1, amdAddress, sizeof(amd));
    }
    UMA::processKext(patcher, 1, amdAddress, sizeof(amd));
    auto& nred = NRed::singleton();
    const std::map<std::string, UInt32> rejected{{"off", 0}, {"os", 2}, {"device", 2}, {"abi", 3},
        {"return", 3}, {"slot", 3}, {"missing", 3}, {"truncated", 3}, {"res_slot_mismatch", 3},
        {"placement_abi", 3}, {"route_batch", 4}, {"route", 4}, {"write_protect", 4}};
    if (const auto entry = rejected.find(scenario); entry != rejected.end()) {
        assert(nred.umaState == entry->second);
        // 拒绝安装时，所有虚表槽必须保持原始函数地址不变。
        assert(readValue<mach_vm_address_t>(amd, accelTableOff + VTableHeaderSize + 0x9B0) == populateAddr);
        for (size_t i = 0; i < ResourceVTableCount; ++i) {
            const size_t prepOff = (scenario == "res_slot_mismatch" && i == 3) ? 0x178 : 0x170;
            assert(readValue<mach_vm_address_t>(amd, 9216 + i * 1024 + VTableHeaderSize + prepOff) == amdPrepAddr);
        }
        return 0;
    }
    assert(routedConfig && routedBatch && nred.umaState == 5 && patcher.attempts == 2);

    // 将运行时回调重绑到可观测的 C++ 测试桩以核对完整行为。
    originalPopulateConfig = &stubPopulate;
    originalBatchMapPrepare = reinterpret_cast<mach_vm_address_t>(&stubBatchPrepare);
    originalResourcePrepare = &stubResPrepare;
    resourceFallback = &stubResFallback;
    getStorageResource = &stubGetStorage;
    queryFreeVidMemory = &stubTotalFree;

    constexpr UInt64 MiB = 1ULL << 20;
    constexpr UInt64 GiB = 1ULL << 30;
    IOService gpu{table, &nred.igpu}, other{table, nullptr};
    const UInt64 dedicated = 2 * GiB;
    memcpy(reinterpret_cast<UInt8*>(&gpu) + AccelDedicatedMemoryOffset, &dedicated, sizeof(dedicated));
    memcpy(reinterpret_cast<UInt8*>(&other) + AccelDedicatedMemoryOffset, &dedicated, sizeof(dedicated));

    // 1. 核对 getDeviceConfig 预算与核显隔离。
    UInt8 device[UMAProfiles::DeviceAcceleratorOffset + sizeof(void*)]{};
    UInt64 output[8]{};
    auto invokeConfig = [&](IOService* owner) {
        memcpy(device + UMAProfiles::DeviceAcceleratorOffset, &owner, sizeof(owner));
        return routedConfig(device, reinterpret_cast<UInt8*>(output));
    };
    assert(invokeConfig(&other) == 0 && output[0] == 1 && output[1] == 4000 && output[2] == 4096 && !other.budget);
    originalResult = -1;
    assert(invokeConfig(&gpu) == -1 && output[0] == 1 && output[1] == 4000 && output[2] == 4096 && !gpu.budget);
    originalResult = 0;
    assert(invokeConfig(&gpu) == 0 && output[0] == (1 | MetalMarker) && output[1] == 11264);
    assert(output[2] == 4096 && output[4] == 11264 && output[5] == 5 && gpu.budget == 11264 && configCalls == 3);

    // 2. 核对 populateAccelConfig：仅在受管核显上清除 0x30000000 可复用孤儿池标志。
    const auto hookedPopulate =
        reinterpret_cast<void (*)(IOService*, UInt8*)>(readValue<mach_vm_address_t>(amd, accelTableOff + VTableHeaderSize + 0x9B0));
    assert(hookedPopulate != reinterpret_cast<void (*)(IOService*, UInt8*)>(populateAddr));
    UInt8 accelCfg[0x40]{};
    hookedPopulate(&other, accelCfg);
    assert(readValue<UInt32>(accelCfg, 0x08) == 0x30844300U);
    hookedPopulate(&gpu, accelCfg);
    assert(readValue<UInt32>(accelCfg, 0x08) == 0x00844300U && populateCalls == 2);

    // 3. 核对 4 张 Resource 虚表均已接入 prepareResource，并验证扫描输出保护与分层分流。
    const auto hookedPrepare =
        reinterpret_cast<bool (*)(void*)>(readValue<mach_vm_address_t>(amd, 9216 + 3 * 1024 + VTableHeaderSize + 0x170));
    for (size_t i = 0; i < ResourceVTableCount; ++i) {
        assert(readValue<mach_vm_address_t>(amd, 9216 + i * 1024 + VTableHeaderSize + 0x170)
               == reinterpret_cast<mach_vm_address_t>(hookedPrepare));
    }

    UInt8 hwMem[0x80]{};
    const void* hwMemPtr = hwMem;
    const mach_vm_address_t vidBody = vidTableSym + VTableHeaderSize;
    auto resetResource = [&](UInt8* res, UInt8* vid, IOService* owner, UInt64 reqBytes, bool canFallback,
                             UInt64 allocated = 0) {
        memset(res, 0, 0x140);
        memset(vid, 0, 0x140);
        memcpy(vid, &vidBody, sizeof(vidBody));
        vid[0x0C] = VidMemoryKindFlag;
        void* resPtr = res;
        memcpy(vid + 0x38, &resPtr, sizeof(resPtr));
        memcpy(vid + 0x40, &reqBytes, sizeof(reqBytes));
        memcpy(vid + 0x110, &hwMemPtr, sizeof(hwMemPtr));
        memcpy(vid + 0x118, &allocated, sizeof(allocated));
        res[0x0E] = canFallback ? ResourceCanFallbackFlag : 0;
        memcpy(res + 0x18, &owner, sizeof(owner));
        void* vidPtr = vid;
        memcpy(res + 0x88, &vidPtr, sizeof(vidPtr));
    };

    UInt8 storage[0x140]{}, view[0x140]{}, vidMem[0x140]{}, mapObj[0x40]{};
    const UInt64 rt4k = 71368704ULL;
    mapObj[0x10] = MapVidMemoryFlag;
    void* vidPtr = vidMem;
    memcpy(mapObj + 0x18, &vidPtr, sizeof(vidPtr));

    // 3a. 空闲显存充足（600 MiB >= 8 * 68.06 MiB = 544.5 MiB）：留在 2 GiB VRAM，不触发回退。
    mockFreeVRAM = 600 * MiB;
    mockStorageOverride = nullptr;
    resetResource(storage, vidMem, &gpu, rt4k, true);
    assert(routedBatch(&gpu, mapObj) && batchCalls == 1);
    assert(hookedPrepare(storage) && prepareCalls == 1 && fallbackCalls == 0);

    // 3b. 空闲显存降至 400 MiB (< 544.5 MiB)，但资源为 DCN 扫描输出 IOSurface (canFallback == false)：
    // 必须 100% 留在 2 GiB 物理预留显存，禁止分流到 GART！
    mockFreeVRAM = 400 * MiB;
    resetResource(storage, vidMem, &gpu, rt4k, false);
    assert(routedBatch(&gpu, mapObj) && batchCalls == 2);
    assert(hookedPrepare(storage) && prepareCalls == 2 && fallbackCalls == 0);

    // 3c. 空闲显存 400 MiB，非受管独显（other）：完全走原生路径，禁止分流。
    resetResource(storage, vidMem, &other, rt4k, true);
    assert(routedBatch(&other, mapObj) && batchCalls == 3);
    assert(hookedPrepare(storage) && prepareCalls == 3 && fallbackCalls == 0);

    // 3d. 空闲显存 400 MiB，已分配物理显存 (allocated != 0)：已在 VRAM 中，禁止重复回退。
    resetResource(storage, vidMem, &gpu, rt4k, true, 0x100000ULL);
    assert(routedBatch(&gpu, mapObj) && batchCalls == 4);
    assert(hookedPrepare(storage) && prepareCalls == 4 && fallbackCalls == 0);

    // 3e. 空闲显存 400 MiB，但底层共享 storage 已处于已准备状态 (prepareCount != 0) 或加速器已停用：禁止中途重绑。
    resetResource(storage, vidMem, &gpu, rt4k, true, 0);
    const UInt32 inFlightCount = 1;
    memcpy(storage + 0x28, &inFlightCount, sizeof(inFlightCount));
    memset(view, 0, sizeof(view));
    IOService* gpuPtr = &gpu;
    memcpy(view + 0x18, &gpuPtr, sizeof(gpuPtr));
    mockStorageOverride = storage;
    assert(routedBatch(&gpu, mapObj) && batchCalls == 5);
    assert(hookedPrepare(view) && prepareCalls == 5 && fallbackCalls == 0);

    resetResource(storage, vidMem, &gpu, rt4k, true, 0);
    gpu.inactive = true;
    assert(routedBatch(&gpu, mapObj) && batchCalls == 6);
    assert(hookedPrepare(view) && prepareCalls == 6 && fallbackCalls == 0);
    gpu.inactive = false;

    // 3f. 空闲显存 400 MiB，Metal IOAccelCommandQueue::coalesceSegment 置位 0xC79 bit 1 期间，
    // 通过纹理视图 (view -> storage) 访问尚未准备的可回退 4K 缓冲：
    // batchMemoryMapPrepare 前置拦截返回 false（不调原生批处理 allocPhysical），
    // 随后 prepareResource 对底层 storage 执行 fallback() 一步到位转入 GART！
    reinterpret_cast<UInt8*>(&gpu)[0xC79] |= 0x02;
    assert(!routedBatch(&gpu, mapObj) && batchCalls == 6);
    assert(hookedPrepare(view) && prepareCalls == 7 && fallbackCalls == 1 && lastFallbackTarget == storage);
    // 回退后 0x88 已变为 SysMemory，后续 batchMemoryMapPrepare 直接放行。
    assert(routedBatch(&gpu, mapObj) && batchCalls == 7);
}
'''

METAL = r'''
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <MetalUMA.hpp>
#if defined(__x86_64__)
#include <sys/mman.h>
#endif

static std::map<std::string, unsigned> properties;
#include "user-cache-dynamic.hpp"

int main()
{
    using namespace MetalUMA;
    const UserCacheResolver::Function methods[] = {
        {0, 0, WorkingSetOriginal, sizeof(WorkingSetOriginal), nullptr, 0, nullptr, 0},
        {0, 0, FlagOriginal, sizeof(FlagOriginal), nullptr, 0, nullptr, 0},
        {0, 0, FlagOriginal, sizeof(FlagOriginal), nullptr, 0, nullptr, 0},
    };
    cache(Images, methods);
    const auto config = imageAddresses[0] + 0x81000;
    blocks[config].resize(0x48);
    constexpr UInt64 metadata[]{0x320, 0x324, 0x328, 0x330};
    put(config, metadata, sizeof(metadata));
    word64(config + SharedSlot, 0x338);
    rel(functionAddresses[0], 7, config + VideoSlot);
    rel(functionAddresses[0], 23, config + SharedSlot);
    rel(functionAddresses[1], 7, config);
    rel(functionAddresses[2], 7, config);
    const UInt8 unified{12}, lowPower{10};
    put(functionAddresses[1] + 16, &unified, 1);
    put(functionAddresses[2] + 16, &lowPower, 1);
    Plan plan{};
    const auto resolvePlan = [&](Plan& output) {
        UInt8 scan[UserSharedCache::Input::ScanSize];
        UserSharedCache::Input input{reader, {}};
        input.scanBuffer = scan;
        return resolve(input, base, 25, output);
    };
    assert(resolvePlan(plan) && plan.verified.siteCount() == SiteCount);
    for (UInt32 i = 0; i < SiteCount; ++i) {
        const auto& site = plan.verified.site(i);
        UInt8 bytes[CodeSize];
        assert(site.address == functionAddresses[i] && reader(site.address, bytes, site.size) == 0);
        assert(memcmp(bytes, site.original, site.size) == 0);
    }
    const auto& flag = plan.sites[1];
    const auto clone = imageAddresses[0] + 0x15000;
    put(clone, flag.original, flag.size);
    rel(clone, 7, config);
    Plan repeated{};
    assert(!resolvePlan(repeated));
    UInt8 zero{};
    put(clone, &zero, 1);
    word64(config + VideoSlot, 0x331);
    assert(!resolvePlan(repeated));
    word64(config + VideoSlot, 0x330);
    rel(functionAddresses[2], 7, config + 8);
    assert(!resolvePlan(repeated));
    rel(functionAddresses[2], 7, config);
    for (const auto& site : plan.sites) { put(site.address, site.patched, site.size); }
    assert(resolvePlan(repeated));
    for (UInt32 i = 0; i < SiteCount; ++i) {
        const auto& site = plan.sites[i];
        const auto& repeat = repeated.sites[i];
        assert(repeat.address == site.address && repeat.size == site.size);
        assert(memcmp(repeat.original, site.original, site.size) == 0);
        assert(memcmp(repeat.patched, site.patched, site.size) == 0);
    }
#if defined(__x86_64__)
    constexpr size_t PageSize = 4096;
    auto* code = static_cast<UInt8*>(mmap(nullptr, PageSize, PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANON, -1, 0));
    assert(code != MAP_FAILED);
    for (UInt32 i = 0; i < SiteCount; ++i) { memcpy(code + i * 64, plan.sites[i].patched, plan.sites[i].size); }
    memcpy(code + 256, metadata, sizeof(metadata[0]));
    assert(UserSharedCache::setRelative(code, 6, reinterpret_cast<UInt64>(code), reinterpret_cast<UInt64>(code + 256)));
    assert(mprotect(code, PageSize, PROT_READ | PROT_EXEC) == 0);
    const auto working = reinterpret_cast<UInt64 (*)(const void*)>(code);
    const auto hasUMA = reinterpret_cast<UInt32 (*)(const void*)>(code + 64);
    const auto isLowPower = reinterpret_cast<UInt32 (*)(const void*)>(code + 128);
    UInt8 object[0x340]{};
    constexpr UInt64 Shared = 11ULL << 30;
    memcpy(object + 0x338, &Shared, sizeof(Shared));
    for (const UInt64 vram : {0ULL, 2ULL << 30, 4ULL << 30}) {
        memcpy(object + 0x330, &vram, sizeof(vram));
        for (UInt32 native : {0U, 1U << 10, 1U << 12, (1U << 10) | (1U << 12)}) {
            memcpy(object + 0x320, &native, sizeof(native));
            assert(hasUMA(object) == (native >> 12 & 1) && isLowPower(object) == (native >> 10 & 1));
            assert(working(object) == (vram ? vram : Shared));
            const auto marked = native | UMAProfiles::MetalMarker;
            memcpy(object + 0x320, &marked, sizeof(marked));
            assert(hasUMA(object) == 1 && isLowPower(object) == 1 && working(object) == Shared);
        }
    }
    assert(munmap(code, PageSize) == 0);
    puts("PASS: x86_64 getters use UMA marker and preserve every unmarked device result");
#endif
    puts("PASS: all three Metal UMA getters resolve after relocation; reject wrong ivar and duplicate; idempotent");
}
'''


def real_image_test(major, x5000, family):
    amd_data, amd_segs, amd_symbols, amd_order = driver_info(x5000)
    io_data, io_segs, io_symbols, io_order = driver_info(family)

    table = vtable_slice(amd_data, amd_segs, amd_symbols[TABLE])
    vid_table = vtable_slice(amd_data, amd_segs, amd_symbols[VID_TABLE])
    res_tables = [vtable_slice(amd_data, amd_segs, amd_symbols[name]) for name in RES_TABLES]

    config = slice_at(io_data, io_segs, io_symbols[CONFIG], 0x124)
    getter = slice_at(io_data, io_segs, io_symbols[WIRED], 13)

    populate = method_slice(amd_data, amd_segs, amd_order, amd_symbols[POPULATE]) + b"\x55\x48\x89\xE5"
    batch_map = method_slice(amd_data, amd_segs, amd_order, amd_symbols[BATCH_MAP]) + b"\x55\x48\x89\xE5"
    res_prep = method_slice(amd_data, amd_segs, amd_order, amd_symbols[RES_PREPARE]) + b"\x55\x48\x89\xE5"
    res_fb = method_slice(amd_data, amd_segs, amd_order, amd_symbols[RES_FALLBACK]) + b"\x55\x48\x89\xE5"
    alloc_phys = method_slice(amd_data, amd_segs, amd_order, amd_symbols[ALLOC_PHYS]) + b"\x55\x48\x89\xE5"
    total_free = method_slice(amd_data, amd_segs, amd_order, amd_symbols[TOTAL_FREE]) + b"\x55\x48\x89\xE5"

    base_prep = method_slice(io_data, io_segs, io_order, io_symbols[BASE_PREPARE]) + b"\x55\x48\x89\xE5"
    base_fb = method_slice(io_data, io_segs, io_order, io_symbols[BASE_FALLBACK]) + b"\x55\x48\x89\xE5"
    get_storage = method_slice(io_data, io_segs, io_order, io_symbols[GET_STORAGE]) + b"\x55\x48\x89\xE5"
    match_reuse = method_slice(io_data, io_segs, io_order, io_symbols[MATCH_REUSE]) + b"\x55\x48\x89\xE5"

    wired_slot = int.from_bytes(table[0x9A0:0x9A8], "little")
    if wired_slot:
        assert wired_slot == io_symbols[WIRED], x5000
    else:
        relocations = subprocess.check_output(["otool", "-rv", str(x5000)], text=True, timeout=60)
        slot_address = f"{amd_symbols[TABLE] + 0x9A0:08x}"
        assert any(line.startswith(slot_address + " ") and line.endswith(WIRED)
                   for line in relocations.splitlines()), x5000

    res_table_checks = "\n".join(
        f'''
        {{
            alignas(8) UInt8 rt[]{{{hex_bytes(rt)}}};
            const Image rtImg{{0, reinterpret_cast<mach_vm_address_t>(rt), sizeof(rt)}};
            size_t pi = 0, fi = 0;
            assert(rtImg.uniqueSlot(rtImg.address, {amd_symbols[RES_PREPARE]}ULL, &pi));
            assert(rtImg.uniqueSlot(rtImg.address, {amd_symbols[RES_FALLBACK]}ULL, &fi));
            if ({idx} == 0) {{ expPrep = pi; expFb = fi; }}
            else {{ assert(pi == expPrep && fi == expFb); }}
        }}'''
        for idx, rt in enumerate(res_tables)
    )

    return f'''
    {{
        assert(supports({major}));
        alignas(8) UInt8 table[]{{{hex_bytes(table)}}};
        alignas(8) UInt8 vidTable[]{{{hex_bytes(vid_table)}}};
        UInt64 textureSlot;
        memcpy(&textureSlot, table + VTableHeaderSize + TextureMemorySlot, sizeof(textureSlot));
        assert(textureSlot == {amd_symbols[TEXTURE]}ULL);
        const Image tableImg{{0, reinterpret_cast<mach_vm_address_t>(table), sizeof(table)}};
        assert(tableImg.uniqueSlot(tableImg.address, {amd_symbols[POPULATE]}ULL));
        assert(readValue<UInt64>(vidTable, VTableHeaderSize) != 0);
        size_t expPrep = 0, expFb = 0;
        {res_table_checks}

        UInt8 config[]{{{hex_bytes(config)}}};
        UInt8 wired[]{{{hex_bytes(getter)}}};
        const Image function{{0, reinterpret_cast<mach_vm_address_t>(config), sizeof(config)}};
        const Image budget{{0, reinterpret_cast<mach_vm_address_t>(wired), sizeof(wired)}};
        assert(function.matches(function.address, ConfigCode, ConfigMask.bytes));
        assert(budget.matches(budget.address, WiredBudgetCode));
        for (size_t offset = 0; offset < sizeof(config); ++offset) {{
            config[offset] ^= 1;
            assert(function.matches(function.address, ConfigCode, ConfigMask.bytes) == !ConfigMask.bytes[offset]);
            config[offset] ^= 1;
        }}
        assert(!function.matches(function.address + 1, ConfigCode, ConfigMask.bytes));
        wired[7] ^= 1;
        assert(!budget.matches(budget.address, WiredBudgetCode));

        const UInt8 popBuf[]{{{hex_bytes(populate)}}};
        const UInt8 batchBuf[]{{{hex_bytes(batch_map)}}};
        const UInt8 resPrepBuf[]{{{hex_bytes(res_prep)}}};
        const UInt8 resFbBuf[]{{{hex_bytes(res_fb)}}};
        const UInt8 allocPhysBuf[]{{{hex_bytes(alloc_phys)}}};
        const UInt8 totalFreeBuf[]{{{hex_bytes(total_free)}}};
        const UInt8 basePrepBuf[]{{{hex_bytes(base_prep)}}};
        const UInt8 baseFbBuf[]{{{hex_bytes(base_fb)}}};
        const UInt8 getStorageBuf[]{{{hex_bytes(get_storage)}}};
        const UInt8 matchReuseBuf[]{{{hex_bytes(match_reuse)}}};

        PlacementLayout pl{{}};
        assert(resolvePlacement(Span::method(popBuf, sizeof(popBuf)), Span::method(batchBuf, sizeof(batchBuf)),
                                Span::method(resPrepBuf, sizeof(resPrepBuf)), Span::method(resFbBuf, sizeof(resFbBuf)),
                                Span::method(allocPhysBuf, sizeof(allocPhysBuf)), Span::method(totalFreeBuf, sizeof(totalFreeBuf)),
                                Span::method(basePrepBuf, sizeof(basePrepBuf)), Span::method(baseFbBuf, sizeof(baseFbBuf)),
                                Span::method(getStorageBuf, sizeof(getStorageBuf)), Span::method(matchReuseBuf, sizeof(matchReuseBuf)),
                                pl));
        assert(pl.configFlags == 0x08 && pl.resAccelerator == 0x18 && pl.resFlags0e == 0x0E
               && pl.resPrepareCount == 0x28 && pl.resVidMemory == 0x88 && pl.memFlags0c == 0x0C
               && pl.memResource == 0x38 && pl.memLength == 0x40 && pl.mapFlags10 == 0x10 && pl.mapMemory == 0x18);
    }}'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--drivers", nargs=3, metavar=("DARWIN", "X5000", "IOACCELERATOR"), action="append", default=[])
    args = parser.parse_args()
    checks = [real_image_test(int(major), Path(amd), Path(family)) for major, amd, family in args.drivers]
    with tempfile.TemporaryDirectory(prefix="nred-uma-") as tmp:
        work = Path(tmp)
        (work / "IOKit").mkdir()
        (work / "IOKit/IOTypes.h").write_text(
            "#pragma once\n#include <stdint.h>\nusing UInt8=uint8_t;using UInt16=uint16_t;"
            "using UInt32=uint32_t;using UInt64=uint64_t;\n"
        )
        compiler = ["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(work),
                    "-I", str(ROOT / "NootedRed"), str(work / "test.cpp"), "-o", str(work / "test")]
        (work / "KextStubs.hpp").write_text(KEXT_STUBS)
        for header in ("Headers/kern_api.hpp", "Headers/kern_mach.hpp", "Headers/kern_patcher.hpp",
                       "Headers/kern_util.hpp", "Kexts.hpp", "NRed.hpp", "PenguinWizardry/KernelVersion.hpp",
                       "PenguinWizardry/PatcherPlus.hpp"):
            file = work / header
            file.parent.mkdir(exist_ok=True)
            file.write_text("#include <KextStubs.hpp>\n")
        (work / "test.cpp").write_text(ROUTING + POLICY.replace("REAL_IMAGES", "\n".join(checks)))
        subprocess.run(compiler, check=True, timeout=60)
        for scenario in ("policy", "off", "os", "device", "abi", "return", "slot", "missing", "truncated",
                         "res_slot_mismatch", "placement_abi", "route_batch", "route", "write_protect",
                         "forward", "reverse", "relocated"):
            subprocess.run([str(work / "test"), scenario], check=True, timeout=60)
        print("PASS: UMA kext order, fail-closed routing, tiered placement and iGPU isolation")
        (work / "test_metal.cpp").write_text(METAL)
        subprocess.run(["clang++", "-std=c++17", "-Wno-unused-function", "-I", str(work),
                        "-I", str(ROOT / "NootedRed"), "-I", str(ROOT / "tools/fixtures"),
                        str(work / "test_metal.cpp"), "-o", str(work / "test_metal")], check=True, timeout=60)
        subprocess.run([str(work / "test_metal")], check=True, timeout=60)


if __name__ == "__main__":
    main()
