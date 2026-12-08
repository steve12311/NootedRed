"""核验 UMA 预算字段和可选的真实驱动 ABI。"""

import argparse
from pathlib import Path
import subprocess
import tempfile

from metal_cache import macho


ROOT = Path(__file__).resolve().parents[1]
CONFIG = "__ZN14IOAccelDevice210get_configEP23IOAccelDeviceConfigData"
WIRED = "__ZN22IOGraphicsAccelerator224getMaxWiredSysMemorySizeEv"
TEXTURE = "__ZN37AMDRadeonX5000_AMDGraphicsAccelerator18totalTextureMemoryEv"
TABLE = "__ZTV43AMDRadeonX5000_AMDVega10GraphicsAccelerator"


def driver_slices(path, requests):
    data = path.read_bytes()
    segments, _, _ = macho(lambda offset, size: data[offset:offset + size], 0)
    symbols = {}
    for line in subprocess.check_output(["nm", "-nm", str(path)], text=True, timeout=60).splitlines():
        fields = line.split()
        if fields and fields[-1] in requests:
            symbols[fields[-1]] = int(fields[0], 16)
    slices = []
    for name, length in requests.items():
        address = symbols[name]
        offset = next(offset + address - start for _, start, _, offset, size in segments
                      if start <= address and address + length <= start + size)
        slices.append(data[offset:offset + length])
    return symbols, slices


def hex_bytes(data):
    return ",".join(str(byte) for byte in data)


POLICY = r'''
static void checkPolicy()
{
    using namespace UMAProfiles;
    assert(!supports(22) && supports(23) && supports(24) && supports(25) && !supports(26));
    constexpr UInt64 GiB = 1ULL << 30;
    constexpr UInt64 nativeBits = 0x0011163800004300;
    constexpr UInt64 umaBits = nativeBits | MetalMarker;
    UInt64 result[8]{nativeBits, 4 * GiB - 64 * (1ULL << 20), 4 * GiB, 2, 11 * GiB, 3, 4, 5};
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
    REAL_IMAGES
    puts("PASS: UMA dynamic ABI match and native budget policy");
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
constexpr IOReturn kIOReturnSuccess = 0;
#define FunctionCast(function, address) reinterpret_cast<decltype(&function)>(address)
static bool bootArgument;
static UInt32 kernelMajor = 25;
static UInt32 pciDevice = 0x1638;
static bool checkKernelArgument(const char* name) { return bootArgument && !strcmp(name, "-NRedUMA"); }
struct Version { UInt32 major() const { return kernelMajor; } };
static Version currentKernelVersion() { return {}; }
struct KernelPatcher {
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
        IOReturn (*to)(const void*, UInt8*);
        mach_vm_address_t& original;
        mach_vm_address_t from{};
    };
    std::map<std::string, mach_vm_address_t> symbols;
    bool routeResult = true;
    unsigned attempts = 0;
    void clearError() {}
    mach_vm_address_t solveSymbol(size_t, const char* name, mach_vm_address_t, size_t) { return symbols[name]; }
    bool routeMultipleLong(size_t, RouteRequest*, size_t, mach_vm_address_t, size_t);
    static bool findPattern(const void* pattern, const void* mask, size_t length, const void* data, size_t size,
                            size_t* offset) {
        assert(length == size && *offset == 0);
        const auto* expected = static_cast<const UInt8*>(pattern);
        const auto* flags = static_cast<const UInt8*>(mask);
        const auto* bytes = static_cast<const UInt8*>(data);
        for (size_t i = 0; i < length; ++i) {
            if ((bytes[i] & (flags ? flags[i] : 0xFF)) != expected[i]) { return false; }
        }
        return true;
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
    IOService* getProvider() const { return provider; }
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

static unsigned calls;
static IOReturn originalResult;
static IOReturn (*routed)(const void*, UInt8*);
static void checkPolicy();
static IOReturn nativeConfig(const void*, UInt8* output) {
    ++calls;
    constexpr UInt64 data[]{1, 4000, 4096, 4, 11264, 5, 6, 7};
    if (output) { memcpy(output, data, sizeof(data)); }
    return originalResult;
}
bool KernelPatcher::routeMultipleLong(size_t id, RouteRequest* route, size_t count, mach_vm_address_t, size_t) {
    assert(id == 2 && count == 1 && !route->symbol && route->from == symbols[UMAProfiles::ConfigSymbol]);
    ++attempts;
    if (!routeResult) { return false; }
    route->original = reinterpret_cast<mach_vm_address_t>(&nativeConfig);
    routed = route->to;
    return true;
}

static void header(UInt8* bytes, UInt8 identity) {
    const UInt32 words[]{0xFEEDFACF, 0x01000007, 0, 0xB, 1, 24, 0, 0, 0x1B, 24};
    memcpy(bytes, words, sizeof(words));
    memset(bytes + sizeof(words), identity, 16);
}

int main(int argc, char** argv) {
    assert(argc == 2);
    using namespace UMAProfiles;
    const std::string scenario = argv[1];
    if (scenario == "policy") { checkPolicy(); return 0; }
    bootArgument = scenario != "off";
    if (scenario == "os") { kernelMajor = 26; }
    if (scenario == "device") { pciDevice = 0xFFFF; }
    UMA::init();
    alignas(8) UInt8 amd[4096]{}, io[4096]{};
    header(amd, 0x01);
    header(io, scenario == "relocated" ? 0xEF : 0x10);
    UInt8* config = io + (scenario == "relocated" ? 1024 : 256);
    memcpy(config, ConfigCode, sizeof(ConfigCode));
    memcpy(io + 768, WiredBudgetCode, sizeof(WiredBudgetCode));
    if (scenario == "relocated") { config[0x24] = 0xA9; config[0x118] = 0x65; }
    if (scenario == "abi") { ++config[0x9A]; }
    if (scenario == "return") { ++config[sizeof(ConfigCode) - 1]; }
    const auto amdAddress = reinterpret_cast<mach_vm_address_t>(amd);
    const auto ioAddress = reinterpret_cast<mach_vm_address_t>(io);
    const mach_vm_address_t amdBudget = amdAddress + 64, wiredBudget = ioAddress + 768, table = amdAddress + 272;
    const auto wiredTarget = scenario == "slot" ? wiredBudget + 1 : wiredBudget;
    memcpy(amd + 272 + TextureMemorySlot, &amdBudget, sizeof(amdBudget));
    memcpy(amd + 272 + WiredBudgetSlot, &wiredTarget, sizeof(wiredTarget));
    KernelPatcher patcher;
    patcher.routeResult = scenario != "route";
    patcher.symbols = {{ConfigSymbol, reinterpret_cast<mach_vm_address_t>(config)}, {WiredBudgetSymbol, wiredBudget},
                       {TextureMemorySymbol, amdBudget}, {AcceleratorVTable, table - VTableHeaderSize}};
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
        {"return", 3}, {"slot", 3}, {"missing", 3}, {"truncated", 3}, {"route", 4}};
    if (const auto entry = rejected.find(scenario); entry != rejected.end()) {
        assert(!routed);
        assert(nred.umaState == entry->second && patcher.attempts == (scenario == "route" ? 1U : 0U));
        return 0;
    }
    assert(routed && nred.umaState == 5 && patcher.attempts == 1);
    IOService gpu{table, &nred.igpu}, other{table, nullptr};
    UInt8 device[UMAProfiles::DeviceAcceleratorOffset + sizeof(void*)]{};
    UInt64 output[8]{};
    auto invoke = [&](IOService* owner) {
        memcpy(device + UMAProfiles::DeviceAcceleratorOffset, &owner, sizeof(owner));
        return routed(device, reinterpret_cast<UInt8*>(output));
    };
    assert(invoke(&other) == 0 && output[0] == 1 && output[1] == 4000 && output[2] == 4096 && !other.budget);
    originalResult = -1;
    assert(invoke(&gpu) == -1 && output[0] == 1 && output[1] == 4000 && output[2] == 4096 && !gpu.budget);
    originalResult = 0;
    assert(invoke(&gpu) == 0 && output[0] == (1 | MetalMarker) && output[1] == 11264);
    assert(output[2] == 4096 && output[4] == 11264 && output[5] == 5 && gpu.budget == 11264 && calls == 3);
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
    amd_symbols, (_, table) = driver_slices(x5000, {TEXTURE: 1, TABLE: 0x9A8})
    io_symbols, (config, getter) = driver_slices(family, {CONFIG: 0x124, WIRED: 13})
    wired_slot = int.from_bytes(table[0x9A0:0x9A8], "little")
    if wired_slot:
        assert wired_slot == io_symbols[WIRED], x5000
    else:
        relocations = subprocess.check_output(["otool", "-rv", str(x5000)], text=True, timeout=60)
        slot_address = f"{amd_symbols[TABLE] + 0x9A0:08x}"
        assert any(line.startswith(slot_address + " ") and line.endswith(WIRED)
                   for line in relocations.splitlines()), x5000
    return f'''
    {{
        assert(supports({major}));
        constexpr UInt8 table[]{{{hex_bytes(table)}}};
        UInt64 textureSlot;
        memcpy(&textureSlot, table + VTableHeaderSize + TextureMemorySlot, sizeof(textureSlot));
        assert(textureSlot == {amd_symbols[TEXTURE]});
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
        for header in ("Headers/kern_api.hpp", "Headers/kern_patcher.hpp", "Headers/kern_util.hpp",
                       "Kexts.hpp", "NRed.hpp", "PenguinWizardry/KernelVersion.hpp", "PenguinWizardry/PatcherPlus.hpp"):
            file = work / header
            file.parent.mkdir(exist_ok=True)
            file.write_text("#include <KextStubs.hpp>\n")
        (work / "test.cpp").write_text(ROUTING + POLICY.replace("REAL_IMAGES", "\n".join(checks)))
        subprocess.run(compiler, check=True, timeout=60)
        for scenario in ("policy", "off", "os", "device", "abi", "return", "slot", "missing", "truncated", "route",
                         "forward", "reverse", "relocated"):
            subprocess.run([str(work / "test"), scenario], check=True, timeout=60)
        print("PASS: UMA kext order, fail-closed routing and iGPU isolation")
        (work / "test_metal.cpp").write_text(METAL)
        subprocess.run(["clang++", "-std=c++17", "-Wno-unused-function", "-I", str(work),
                        "-I", str(ROOT / "NootedRed"), "-I", str(ROOT / "tools/fixtures"),
                        str(work / "test_metal.cpp"), "-o", str(work / "test_metal")], check=True, timeout=60)
        subprocess.run([str(work / "test_metal")], check=True, timeout=60)


if __name__ == "__main__":
    main()
