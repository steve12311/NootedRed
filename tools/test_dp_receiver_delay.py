import re
import subprocess
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main():
    source = (ROOT / 'NootedRed/X6000FB.cpp').read_text()
    patterns = re.findall(r'^static const UInt8 kDpReceiverPowerCtrlPattern\w*\[\].*?;', source, re.M | re.S)
    install, wrapper = (
        re.search(rf'^void X6000FB::{name}\(.*?^\}}', source, re.M | re.S)[0]
        for name in ('installDpReceiverDelay', 'wrapDpReceiverPowerCtrl')
    )
    affected = re.search(r'^static bool needsRenoirWakeFix\(\).*?^\}', source, re.M | re.S)[0]
    assert len(patterns) == 2
    assert 'installDpReceiverDelay(patcher, id, slide, size);' in source
    test = r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
using UInt8 = uint8_t;
using UInt32 = uint32_t;
using mach_vm_address_t = uintptr_t;
struct KernelVersion {
    int major, minor;
    bool majorMatches(KernelVersion other) const { return major == other.major; }
    bool operator>=(KernelVersion other) const {
        return major > other.major || (major == other.major && minor >= other.minor);
    }
};
constexpr KernelVersion MACOS_14_4{23, 4}, MACOS_15{24, 0};
static KernelVersion version;
static KernelVersion currentKernelVersion() { return version; }
struct LiluAPI {
    enum { RunningNormal = 1, RunningRecovery = 2 };
    int mode;
    int getRunMode() const { return mode; }
} lilu;
static unsigned applied;
struct NRed {
    struct Hardware { unsigned deviceID; } asic;
    unsigned revision;
    static NRed& singleton() { static NRed nred; return nred; }
    const Hardware& getASICProfile() const { return asic; }
    unsigned getPciRevision() const { return revision; }
    void setProp32(const char* key, unsigned value) const {
        assert(!strcmp(key, "NRedDPDelayApplied"));
        applied = value;
    }
};
static bool forceOn, forceOff;
static bool checkKernelArgument(const char* name) {
    if (!strcmp(name, "-NRedDPDelay")) { return forceOn; }
    assert(!strcmp(name, "-NRedNoDPDelay"));
    return forceOff;
}
struct KernelPatcher {
    bool canRoute, cleared{false};
    unsigned matchedLength{0};
    void clearError() { cleared = true; }
};
namespace PenguinWizardry {
struct PatternRouteRequest {
    unsigned length;
    template<size_t N>
    PatternRouteRequest(const char* symbol, void(*)(void*, bool), mach_vm_address_t&, const UInt8 (&)[N])
        : length{N} { assert(!strcmp(symbol, "_dp_receiver_power_ctrl")); }
    bool route(KernelPatcher& patcher, size_t, mach_vm_address_t, size_t, bool unique) {
        assert(unique && !patcher.matchedLength);
        patcher.matchedLength = length;
        return patcher.canRoute;
    }
};
}
#define SYSLOG(...) ((void)0)
#define FunctionCast(wrapper, original) reinterpret_cast<decltype(&wrapper)>(original)
static bool originalCalled, delayCalled;
static bool expectedPowerOn;
static int linkStorage;
static void original(void* link, bool powerOn) {
    assert(link == &linkStorage && powerOn == expectedPowerOn && !originalCalled && !delayCalled);
    originalCalled = true;
}
static void IOSleep(unsigned ms) {
    assert(originalCalled && !delayCalled && ms == 250);
    delayCalled = true;
}
struct X6000FB {
    mach_vm_address_t orgDpReceiverPowerCtrl{reinterpret_cast<mach_vm_address_t>(&original)};
    static X6000FB& singleton() { static X6000FB fb; return fb; }
    void installDpReceiverDelay(KernelPatcher&, size_t, mach_vm_address_t, size_t);
    static void wrapDpReceiverPowerCtrl(void*, bool);
};
'''
    checks = r'''
int main() {
    struct Case {
        unsigned device, revision;
        KernelVersion os;
        int mode;
        bool on, off;
        unsigned patternSize;
    };
    constexpr auto modern = sizeof(kDpReceiverPowerCtrlPattern1404);
    constexpr auto legacy = sizeof(kDpReceiverPowerCtrlPattern);
    const Case cases[] = {
        {0x1636, 0xD8, {24, 6}, 1, false, false, modern},
        {0x1636, 0xD8, {24, 6}, 1, false, true,  0},
        {0x1636, 0xD8, {24, 6}, 1, true,  true,  0},
        {0x1636, 0xD9, {24, 6}, 1, false, false, 0},
        {0x164C, 0xD8, {24, 6}, 1, false, false, 0},
        {0x1636, 0xD8, {25, 0}, 1, false, false, 0},
        {0x1636, 0xD8, {24, 6}, 2, false, false, 0},
        {0x1636, 0xD8, {24, 6}, 2, true,  false, modern},
        {0x15D8, 0x00, {23, 3}, 1, true,  false, legacy},
        {0x15D8, 0x00, {23, 4}, 1, true,  false, modern},
    };
    for (const auto& c : cases) {
        NRed::singleton() = {{c.device}, c.revision};
        version = c.os;
        lilu.mode = c.mode;
        forceOn = c.on;
        forceOff = c.off;
        for (bool canRoute : {false, true}) {
            KernelPatcher patcher{canRoute};
            applied = 2;
            X6000FB::singleton().installDpReceiverDelay(patcher, 1, 2, 3);
            assert(patcher.matchedLength == c.patternSize);
            assert(patcher.cleared == (c.patternSize && !canRoute));
            assert(applied == (c.patternSize && canRoute));
        }
    }
    for (bool powerOn : {false, true}) {
        originalCalled = delayCalled = false;
        expectedPowerOn = powerOn;
        X6000FB::wrapDpReceiverPowerCtrl(&linkStorage, powerOn);
        assert(originalCalled && delayCalled);
    }
}
'''
    with tempfile.TemporaryDirectory() as directory:
        cpp = Path(directory) / 'test.cpp'
        binary = cpp.with_suffix('')
        cpp.write_text('\n'.join([test, *patterns, affected, install, wrapper, checks]))
        subprocess.run(['xcrun', 'clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                        str(cpp), '-o', str(binary)], check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=60)


if __name__ == '__main__':
    main()
