from pathlib import Path
import subprocess
import tempfile

from radeon_image_fixture import prepare

ROOT = Path(__file__).resolve().parents[1]

SOURCE = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>
using UInt8 = uint8_t;
using UInt16 = uint16_t;
using UInt32 = uint32_t;
using SInt32 = int32_t;
using IOReturn = int;
using mach_vm_address_t = uintptr_t;
constexpr int KERN_SUCCESS = 0;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr IOReturn kIOReturnInternalError = static_cast<int>(0xe00002c9);
constexpr UInt32 kIOWindowServerActiveAttribute = 0x77737276;
constexpr UInt32 kIOWSAA_StateMask = 15, kIOWSAA_To_Accelerated = 3;
constexpr UInt32 kIOWSAA_DriverOpen = 5, kIOWSAA_Transactional = 16;
constexpr UInt32 F_ERROR = 1, F_RELATIVE = 2, F_MODRM = 4;
constexpr UInt32 getBit(unsigned n) { return 1U << n; }
template<class T, size_t N> constexpr size_t arrsize(const T (&)[N]) { return N; }
template<class T> T& getMember(void* base, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<UInt8*>(base) + offset);
}
#define SYSLOG(...)
#define SYSLOG_COND(cond, ...) (void)(cond)
struct Disassembler {
    struct hde_t { UInt32 flags, modrm_mod, modrm_rm, opcode; };
    static size_t hdeDisasm(uintptr_t, hde_t*) { return 0; }
};
struct KernelPatcher {
    struct RouteRequest {
        template<class T> RouteRequest(const char*, T, T&) {}
        uintptr_t from = 0;
    };
    bool routeMultiple(size_t, RouteRequest*, size_t, uintptr_t, size_t) { return false; }
    static constexpr int kernelWriteLock = 0;
    uintptr_t solveSymbol(size_t, const char*, uintptr_t, size_t, bool) { return 0; }
    void clearError() {}
};
struct MachInfo { static int setKernelWriting(bool, int) { return 0; } };
struct IOService {
    alignas(8) UInt8 data[0x9400]{};
    IOService* provider = nullptr;
    bool framebuffer = false;
    IOService* getProvider() { return provider; }
    bool metaCast(const char*) { return framebuffer; }
};
struct NRed {
    static inline IOService* owner;
    static NRed singleton() { return {}; }
    bool ownsIGPU(IOService* provider) { return provider == owner; }
};
RADEON_IMAGE
#include <RecoveryFramebuffer.hpp>
using namespace RecoveryFramebuffer;

static IOService fb, pci, other;
alignas(8) static UInt8 controller[0x8000], agdc[0x128], active[0x800], connected[0x800];
alignas(8) static UInt8 links[2][0x60], detected[2][16], committed[2][16];
static IOReturn result;
static bool accelerator, failCommit, failBinding;
static unsigned commits, bindings;
static unsigned long observedFlags;

static void testFramebuffer(const Layout& offsets) {
    layout = offsets;
    fb = {};
    memset(links, 0, sizeof(links));
    memset(detected, 0, sizeof(detected));
    memset(committed, 0, sizeof(committed));
    memset(active, 0, sizeof(active));
    memset(connected, 0, sizeof(connected));
    fb.provider = NRed::owner = &pci;
    fb.framebuffer = true;
    commits = bindings = 0;
    hasAccelerator = [](void*) { return accelerator; };
    numLinks = [](void*) -> UInt8 { return 2; };
    getLink = [](void*, UInt8 index) -> void* { assert(index < 2); return links[index]; };
    getFramebuffer = [](void*, UInt8 index) { assert(index == 0); return &fb; };
    detectedStatus = [](void* link) -> void* { return detected[link == links[1]]; };
    activeStatus = [](void* link) -> void* { return committed[link == links[1]]; };
    commitStatus = [](void* link, void* status) -> IOReturn {
        assert(link == links[1] && status == detected[1]);
        ++commits;
        if (failCommit) { return kIOReturnInternalError; }
        memcpy(committed[1], status, sizeof(committed[1]));
        return kIOReturnSuccess;
    };
    bindPanel = [](IOService* fb) -> IOReturn {
        ++bindings;
        assert(links[1][0x47] == 1 && links[0][0x47] == 0);
        if (!failBinding) { getMember<UInt8>(fb, layout.flags) |= 0x20; }
        return kIOReturnSuccess;
    };
    originalReport = [](IOService*) { return 42; };
    originalValidate = [](void*, UInt32, void*, void*) { return result; };
    originalWindowServer = [](IOService*, UInt32, UInt32 value) { return static_cast<IOReturn>(value); };
    getMember<void*>(&fb, layout.controller) = getMember<void*>(agdc, 0x118) = controller;
    getMember<void*>(&fb, layout.activePath) = active;
    getMember<void*>(&fb, layout.connectedPath) = connected;
    getMember<UInt32>(active, 8) = BootMode;
    for (UInt32 i = 0; i < 2; ++i) {
        getMember<UInt32>(links[i], 0x18) = getMember<UInt32>(detected[i], 0) = i;
        links[i][0x40] = detected[i][4] = 1;
        getMember<UInt32>(detected[i], 8) = i ? SIGNAL_TYPE_EDP : SIGNAL_TYPE_DISPLAY_PORT;
        getMember<UInt32>(detected[i], 12) = 128;
    }

    for (auto* flag : {&links[0][0x47], &links[1][0x45], &active[layout.online]}) {
        *flag = 1;
        assert(report(&fb) == 42 && commits == 0 && bindings == 0);
        *flag = 0;
    }
    failCommit = true;
    assert(report(&fb) == 42 && commits == 1 && bindings == 0);
    failCommit = false;
    failBinding = true;
    assert(report(&fb) == 42 && commits == 2 && bindings == 1 && !links[1][0x47]);
    failBinding = false;
    assert(report(&fb) == 42 && commits == 2 && bindings == 2 && links[1][0x47]);
    assert(report(&fb) == 42 && bindings == 2);

    auto* path = fb.data + layout.connectedPath + sizeof(void*);
    UInt32 timing = 0;
    getMember<UInt32>(path, LinkCount) = 1;
    getMember<UInt32>(path, layout.linkIndex) = 1;
    path[layout.online] = 1;
    result = kIOReturnInternalError;
    assert(validate(agdc, 0, &timing, path) == kIOReturnSuccess);
    assert(validate(agdc, 1, &timing, path) == result);
    assert(validate(agdc, 0, &timing, path + 8) == result);
    assert(validate(agdc, 0, nullptr, path) == result);
    accelerator = true;
    assert(validate(agdc, 0, &timing, path) == result);
    assert(windowServer(&fb, kIOWindowServerActiveAttribute, 0x13) == 0x13);
    accelerator = false;
    fb.provider = &other;
    assert(validate(agdc, 0, &timing, path) == result);
    assert(windowServer(&fb, kIOWindowServerActiveAttribute, 0x13) == 0x13);
    fb.provider = &pci;
    result = static_cast<IOReturn>(0xe00002e6);
    assert(validate(agdc, 0, &timing, path) == result);
    layoutReady = true;
    assert(windowServer(&fb, kIOWindowServerActiveAttribute, 0x13) == 0);
    assert(windowServer(&fb, kIOWindowServerActiveAttribute, 0x15) == 5);
    assert(windowServer(&fb, kIOWindowServerActiveAttribute, 0x17) == 0x17);
    assert(windowServer(&fb, 0, 0x13) == 0x13);
    layoutReady = false;

    UInt8 gamma[16]{};
    getMember<void*>(&fb, layout.gammaTable) = gamma;
    getMember<UInt32>(active, 8) = 0x80000000;
    getMember<UInt32>(active, LinkCount) = 1;
    active[layout.online] = gamma[0xE] = 1;
    setGamma = [](IOService*, UInt32 channels, UInt32 samples, UInt32 width, void* data, bool) -> IOReturn {
        assert(channels == 1 && samples == 256 && width == 12 && data == ramp);
        getMember<UInt8>(getMember<void*>(&fb, layout.gammaTable), 0xE) = 0;
        return kIOReturnSuccess;
    };
    originalProgram = [](IOService*) { return result; };
    assert(program(&fb) == result && gamma[0xE]);
    result = kIOReturnSuccess;
    getMember<UInt32>(active, layout.windowServerState) = 3;
    assert(program(&fb) == result && gamma[0xE]);
    getMember<UInt32>(active, layout.windowServerState) = 0;
    assert(program(&fb) == result && !gamma[0xE]);
}

int main() {
    for (const Layout& offsets : {
        Layout{0x1D8, 0x4A88, 0x4400, 0x4408, 0x49DC, 0x539, 0xE8, 0x4A50, 0x578},
        Layout{0x1D8, 0x4A98, 0x4400, 0x4408, 0x49FC, 0x539, 0xE8, 0x4A60, 0x578},
        Layout{0x1E0, 0x4B60, 0x4408, 0x4410, 0x4AC4, 0x5F9, 0xEC, 0x4B28, 0x638},
        Layout{0x1E0, 0x8A40, 0x81C8, 0x81D0, 0x89A4, 0x719, 0xEC, 0x8A08, 0x758}
    }) { testFramebuffer(offsets); }

    originalWrangler = [](IOService*, UInt32, unsigned long* input, unsigned long, unsigned long*, unsigned long*,
                          void*) -> IOReturn { observedFlags = *input; return kIOReturnSuccess; };
    unsigned long read = 4;
    unsigned long request = 3;
    wrangler(&fb, 3, &request, 4, nullptr, &read, nullptr);
    assert(observedFlags == 3 && request == 3);
    wrangler(&fb, 3, &request, 4, nullptr, nullptr, nullptr);
    assert(observedFlags == 1 && request == 3);
    fb.provider = &other;
    wrangler(&fb, 3, &request, 4, nullptr, nullptr, nullptr);
    assert(observedFlags == 3);
    puts("PASS: Recovery panel binding, AGDC policy, controller matching and CPU scanout");
}
'''


def main():
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        stubs = work / 'stubs'
        source = prepare(stubs, SOURCE)
        for name in ('Headers/kern_disasm.hpp', 'Headers/kern_util.hpp', 'NRed.hpp', 'IOKit/graphics/IOGraphicsTypes.h'):
            path = stubs / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('#pragma once\n')
        exe = work / 'test'
        subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', str(stubs),
                        '-I', str(ROOT / 'NootedRed'), '-x', 'c++', '-', '-o', str(exe)],
                       input=source, text=True, check=True, timeout=60)
        subprocess.run([exe], check=True, timeout=60)


if __name__ == '__main__':
    main()
