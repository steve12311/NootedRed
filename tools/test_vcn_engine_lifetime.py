"""验证 VCN 引擎只挂接 free，并在引擎释放时解除恢复绑定。"""
from pathlib import Path
import subprocess

from radeon_image_fixture import prepare
from test_vcn_native_load import function

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vcn/engine-lifetime'


HARNESS = r'''
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

using SInt32 = int32_t;
using UInt8 = uint8_t;
using UInt32 = uint32_t;
using UInt64 = uint64_t;
using mach_vm_address_t = uintptr_t;
constexpr int KERN_SUCCESS = 0;
static bool writable, denyWrite;
static unsigned nativeFrees;
struct EngineClass { unsigned getClassSize() const { return 0x300; } } engineMeta, *engineClass = &engineMeta;
namespace VCNRecovery {
    static void* bound;
    static void bind(void* engine, unsigned size) { assert(size == 0x300 && !bound); bound = engine; }
    static void unbind(void* engine) { assert(engine == bound); bound = nullptr; }
}
struct KernelPatcher {
    static constexpr size_t KernelID = 0;
    static constexpr int kernelWriteLock = 0;
    std::map<std::string, uintptr_t> symbols;
    uintptr_t solveSymbol(size_t, const char* name, uintptr_t = 0, size_t = 0, bool = false) {
        return symbols[name];
    }
    void clearError() {}
};
struct MachInfo {
    static int setKernelWriting(bool value, int) {
        if (value && denyWrite) { return 1; }
        assert(writable != value);
        writable = value;
        return KERN_SUCCESS;
    }
};
RADEON_IMAGE
FUNCTIONS

static void nativeFree(void*) { ++nativeFrees; }

int main() {
    alignas(uintptr_t) std::array<UInt8, 4096> memory{};
    auto base = reinterpret_cast<uintptr_t>(memory.data());
    auto table = base + 0x100;
    auto slots = reinterpret_cast<uintptr_t*>(table + 16);
    auto* freeSlot = &slots[0x98 / 8];
    std::fill(slots, slots + 0x2E0 / 8, base + 0x400);
    *freeSlot = base + 0x500;
    KernelPatcher patcher;
    patcher.symbols = {
        {"__ZTV30AMDRadeonX6000_AMDVCN2HWEngine", table},
        {"__ZN30AMDRadeonX6000_AMDVCN2HWEngine4freeEv", *freeSlot},
    };
    const RadeonImage::Resolver resolver{patcher, 1, {base, memory.size()}};
    const auto unchanged = memory;
    denyWrite = true;
    installEngineFree(resolver);
    assert(unchanged == memory && !engineVtable && !writable);
    denyWrite = false;
    freeSlot[1] = *freeSlot;
    installEngineFree(resolver);
    assert(!engineVtable && !writable);
    freeSlot[1] = base + 0x400;
    installEngineFree(resolver);
    assert(engineVtable == table + 16 && !writable);
    assert(*freeSlot == reinterpret_cast<uintptr_t>(freeEngine));
    assert(reinterpret_cast<uintptr_t>(freeEngineOriginal) == base + 0x500);
    *freeSlot = base + 0x500;
    assert(memory == unchanged);

    freeEngineOriginal = nativeFree;
    uintptr_t engine = engineVtable, other = engineVtable, wrong = table;
    bindEngine(nullptr);
    bindEngine(&wrong);
    assert(!bridgedEngine && !VCNRecovery::bound);
    bindEngine(&engine);
    bindEngine(&other);
    freeEngine(&other);
    assert(bridgedEngine == &engine && VCNRecovery::bound == &engine);
    freeEngine(&engine);
    assert(!bridgedEngine && !VCNRecovery::bound && nativeFrees == 2);
    bindEngine(&engine);
    assert(bridgedEngine == &engine);
    freeEngine(&engine);
    puts("PASS VCN native lifecycle, unique free slot, engine scope and recovery unbind");
}
'''


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    source = (ROOT / 'NootedRed/VCN.cpp').read_text()
    declarations = source[source.index('    void (*freeEngineOriginal)'):source.index('    bool supported()')]
    hooks = '\n'.join(function(source, name) for name in ('void bindEngine(', 'void freeEngine(', 'void installEngineFree('))
    stubs = WORK / 'stubs'
    harness = WORK / 'test.cpp'
    executable = WORK / 'test'
    harness.write_text(prepare(stubs, HARNESS).replace('FUNCTIONS', declarations + hooks))
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I'+str(stubs), '-I'+str(ROOT/'NootedRed'), str(harness), '-o', str(executable)], check=True, timeout=60)
    subprocess.run([str(executable)], check=True, timeout=60)


if __name__ == '__main__':
    main()
