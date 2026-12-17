"""验证 VCN 队列等待、原生释放顺序和实际驱动的 ABI 匹配。"""
import argparse
from pathlib import Path
from struct import unpack
import subprocess

from kext_binary import driver
from test_vcn_native_load import function
from test_vcn_recovery import image

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vcn/queue-drain'


def method_window(read, address, cap):
    prologue = bytes.fromhex('554889e5')
    data = read(address, cap)
    assert data.startswith(prologue)
    end = data.find(prologue, len(prologue))
    return data if end < 0 else data[:end]


def native_test(old, new, label):
    pairs = []
    for path in (old, new):
        names, _, read = image(path)
        version = path.name[-4:]
        replay = names[f'__ZN30AMDRadeonX{version}_AMDAccelChannel22resetHardwareAndReplayEv']
        wait = names[f'__ZN30AMDRadeonX{version}_AMDAccelChannel16waitForTimestampEj']
        pairs.append((method_window(read, replay, 0x400), wait - replay))
    stop = names['__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel']
    suspend = names['__ZN29AMDRadeonX6000_AMDVCNHWEngine21setSuspendResumeStateEb']
    data = {'oldReplay': pairs[0][0], 'newReplay': pairs[1][0],
            'stop': method_window(read, stop, 0x400), 'suspend': method_window(read, suspend, 0x500)}
    for suffix in ('AMDVCNHWChannel', 'AMDVCN2DecChannel', 'AMDVCN2EncChannel', 'AMDVCN2EncLLQChannel'):
        table, = (value for key, value in names.items() if key.startswith('__ZTV') and key.endswith('_' + suffix))
        address, = unpack('<Q', read(table + 16 + 0x120, 8))
        assert read(address & 0xFFFFFFFFFFFF, 9) == bytes.fromhex('554889e58b470c5dc3')
    arrays = '\n'.join(f'UInt8 {key}[]{{{", ".join(f"0x{b:02x}" for b in raw)}}};' for key, raw in data.items())
    return f'''
    {{
        {arrays}
        const auto target = [](const UInt8* base, intptr_t delta) {{
            return reinterpret_cast<const UInt8*>(reinterpret_cast<uintptr_t>(base) + delta);
        }};
        VCNQueueLayout::DrainLayout actual{{}};
        VCNQueueLayout::AccelChannels oldLayout{{}}, newLayout{{}};
        assert(VCNQueueLayout::readStop(stop, sizeof(stop), actual.stop));
        assert(VCNQueueLayout::readSuspend(suspend, sizeof(suspend), target(suspend, {wait - suspend}), actual));
        assert(VCNQueueLayout::readAccelChannels(oldReplay, sizeof(oldReplay), target(oldReplay, {pairs[0][1]}), oldLayout));
        assert(VCNQueueLayout::readAccelChannels(newReplay, sizeof(newReplay), target(newReplay, {pairs[1][1]}), newLayout));
        assert(oldLayout.array == 0x1A78 && oldLayout.count == 0x1E78 && oldLayout.submitted == actual.submitted);
        assert(newLayout == oldLayout);
        assert(!VCNQueueLayout::readAccelChannels(oldReplay, sizeof(oldReplay), target(oldReplay, {pairs[0][1] + 1}), oldLayout));
        assert(actual.stop.users[1] == actual.stop.users[0] + 4);
        assert(actual.stop.enabled == 0x10 && actual.stop.releaseSlot == 0x2D8);

        size_t offsets[VCNQueueLayout::SuspendLookups]{{}};
        assert(VCNQueueLayout::findSuspendLookups(suspend, sizeof(suspend), actual.accelerator, offsets));
        assert(!VCNQueueLayout::findSuspendLookups(suspend, sizeof(suspend), actual.accelerator + 8, offsets));
        suspend[offsets[2] + 17] ^= 1;
        assert(!VCNQueueLayout::findSuspendLookups(suspend, sizeof(suspend), actual.accelerator, offsets));
        suspend[offsets[2] + 17] ^= 1;
        assert(VCNQueueLayout::findSuspendLookups(suspend, sizeof(suspend), actual.accelerator, offsets));
        const auto pristine = std::vector<UInt8>(suspend, suspend + sizeof(suspend));
        for (size_t offset : offsets) {{
            constexpr uintptr_t Destination = 0xFFFFFF8001234567ULL;
            VCNQueueLayout::replaceSuspendLookup(suspend + offset, Destination);
            auto* code = suspend + offset;
            const UInt8 args[] = {{0x4C,0x89,0xF6,0x48,0xB8}};
            uintptr_t encoded;
            memcpy(&encoded, code + 5, sizeof(encoded));
            assert(!memcmp(code, args, sizeof(args)) && encoded == Destination && code[13] == 0xFF && code[14] == 0xD0);
            for (size_t byte = 15; byte < sizeof(VCNQueueLayout::SuspendLookup); ++byte) {{ assert(code[byte] == 0x90); }}
        }}
        for (size_t byte = 0; byte < pristine.size(); ++byte) {{
            bool patched = false;
            for (size_t offset : offsets) {{ patched |= byte >= offset && byte - offset < sizeof(VCNQueueLayout::SuspendLookup); }}
            if (!patched) {{ assert(suspend[byte] == pristine[byte]); }}
        }}
        puts("PASS {label} VCN stop, verified index getter, checked channel array and all eight suspend lookups");
    }}
'''


HARNESS = r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <VCNQueueLayout.hpp>
#define LIBKERN_RETURNS_NOT_RETAINED

using mach_vm_address_t = uintptr_t;
struct OSMetaClass {
    unsigned tag, size;
    unsigned getClassSize() const { return size; }
};
struct OSMetaClassBase {
    uintptr_t* table;
    unsigned tag;
    UInt32 stamp;
    unsigned references = 0;
    void retain() { ++references; }
    void release() { assert(references); --references; }
};
using OSObject = OSMetaClassBase;
using IOService = OSMetaClassBase;
struct RadeonImage {
    uintptr_t start;
    size_t size;
    bool contains(uintptr_t address, size_t length) const {
        return start && address >= start && length <= size && address - start <= size - length;
    }
    template<typename T> static T read(const void* base, size_t offset) {
        T value;
        memcpy(&value, static_cast<const UInt8*>(base) + offset, sizeof(value));
        return value;
    }
};
struct IOWorkLoop {
    bool held = false, busy = false;
    unsigned entered = 0, left = 0, references = 0;
    bool inGate() const { return held; }
    void retain() { ++references; }
    void release() { assert(references); --references; }
protected:
    virtual bool tryCloseGate() {
        if (busy) { return false; }
        assert(!held);
        ++entered;
        return held = true;
    }
    virtual void openGate() {
        assert(held);
        ++left;
        held = false;
    }
} workLoop;

struct Engine {
    UInt8 padding[0x10]{};
    UInt8 enabled{1};
    IOService* accelerator;
    OSMetaClassBase* channels[3];
    UInt32 users[2]{1, 1};
};
static VCNQueueLayout::DrainLayout drainLayout{
    {{offsetof(Engine, users), offsetof(Engine, users) + sizeof(UInt32)}, offsetof(Engine, enabled), 0x2D8},
    offsetof(Engine, accelerator), {offsetof(Engine, channels), offsetof(Engine, channels) + sizeof(void*),
                                   offsetof(Engine, channels) + 2 * sizeof(void*)},
    offsetof(OSMetaClassBase, stamp)
};
struct Accelerator {
    IOService object;
    OSMetaClassBase* list[VCNQueueLayout::AccelChannels::Capacity]{};
    UInt32 count = 3;
};
static VCNQueueLayout::AccelChannels channels5000{offsetof(Accelerator, list), offsetof(Accelerator, count),
                                                   offsetof(OSMetaClassBase, stamp)};
static VCNQueueLayout::AccelChannels channels6000 = channels5000;
RadeonImage x5000Image{}, x6000Image{
    reinterpret_cast<uintptr_t>(VCNQueueLayout::ChannelIndexGetter), sizeof(VCNQueueLayout::ChannelIndexGetter)
};
OSMetaClass acceleratorClass{1, sizeof(Accelerator)}, channelClass{2, sizeof(OSMetaClassBase)},
            wrongClass{3, sizeof(OSMetaClassBase)}, engineMeta{4, sizeof(Engine)},
            newAccelClass{5, sizeof(Accelerator)}, newChannelClass{6, sizeof(OSMetaClassBase)}, *engineClass = &engineMeta;
struct { OSMetaClass* oldClass; OSMetaClass* newClass; } pairs[3]{
    {&acceleratorClass, &newAccelClass}, {&wrongClass, nullptr}, {&channelClass, &newChannelClass}
};
void* bridgedEngine = nullptr;
mach_vm_address_t stopQueueOriginal, safeCastOriginal, wait6000Original;
using WaitForTimestamp = bool (*)(void*, UInt32);
WaitForTimestamp wait5000;
UInt32 workLoopOwner = 0, waitBridgeCalls = 0;
namespace VCN {
    bool enabled = true;
    bool allocated() { return enabled; }
}
struct NRed {
    static NRed& singleton() { static NRed red; return red; }
    void setProp32(const char* key, UInt32 calls) {
        assert(!strcmp(key, "NRedVCNWaitBridgeCalls") && calls == waitBridgeCalls);
    }
};
IOWorkLoop* (*hardwareWorkLoop)(const IOService*) = [](const IOService*) { return &workLoop; };

FUNCTIONS

static OSMetaClassBase channels[3]{{nullptr, 2, 5}, {nullptr, 2, 13}, {nullptr, 2, 21}};
static bool completion = true, nativeResult = true, callerGated = false, nativeGated = false, compete = false;
static unsigned advances = 0;
static std::vector<UInt32> calls;

int main() {
    uintptr_t acceleratorTable[0x1A0 / sizeof(void*) + 1]{};
    uintptr_t hardwareTable[0x120 / sizeof(void*) + 1]{};
    Accelerator accelerator{{acceleratorTable, 1, 0}};
    OSMetaClassBase hw[3]{{hardwareTable, 0, 0}, {hardwareTable, 0, 1}, {hardwareTable, 0, 2}};
    Engine engine, other;
    engine.accelerator = &accelerator.object;
    for (unsigned i = 0; i < 3; ++i) {
        engine.channels[i] = &hw[i];
        accelerator.list[i] = &channels[i];
    }
    bridgedEngine = &engine;
    safeCastOriginal = reinterpret_cast<uintptr_t>(+[](const OSMetaClassBase* obj, const OSMetaClass* type) {
        return obj && obj->tag == type->tag ? const_cast<OSMetaClassBase*>(obj) : nullptr;
    });
    acceleratorTable[0x1A0 / sizeof(void*)] = reinterpret_cast<uintptr_t>(+[](void*, UInt32) -> void* {
        assert(false && "the reserved accelerator slot was called");
        return nullptr;
    });
    auto& indexSlot = hardwareTable[VCNQueueLayout::ChannelIndexSlot / sizeof(void*)];
    indexSlot = reinterpret_cast<uintptr_t>(VCNQueueLayout::ChannelIndexGetter);
    assert(suspendChannel(&hw[0], &accelerator.object) == &channels[0]);
    assert(!suspendChannel(&hw[0], nullptr));
    assert(!suspendChannel(nullptr, &accelerator.object));
    assert(!suspendChannel(&hw[0], &hw[1]));
    hw[0].stamp = 3;
    assert(!suspendChannel(&hw[0], &accelerator.object));
    hw[0].stamp = ~0U;
    assert(!suspendChannel(&hw[0], &accelerator.object));
    hw[0].stamp = 0;
    accelerator.count = VCNQueueLayout::AccelChannels::Capacity + 1;
    assert(!suspendChannel(&hw[0], &accelerator.object));
    accelerator.count = 3;
    indexSlot = acceleratorTable[0x1A0 / sizeof(void*)];
    assert(!suspendChannel(&hw[0], &accelerator.object));
    indexSlot = reinterpret_cast<uintptr_t>(VCNQueueLayout::ChannelIndexGetter);
    Accelerator nativeAccelerator{{acceleratorTable, 5, 0}};
    OSMetaClassBase nativeChannel{nullptr, 6, 7};
    nativeAccelerator.list[0] = &nativeChannel;
    assert(suspendChannel(&hw[0], &nativeAccelerator.object) == &nativeChannel);
    nativeAccelerator.list[0] = &channels[0];
    assert(!suspendChannel(&hw[0], &nativeAccelerator.object));
    wait5000 = +[](void* obj, UInt32 stamp) {
        assert(workLoop.held == callerGated);
        auto* channel = static_cast<OSMetaClassBase*>(obj);
        assert(channel->stamp == stamp && channel->references == 1);
        calls.push_back(stamp);
        if (advances) { ++channel->stamp; --advances; }
        if (compete) { workLoop.busy = true; }
        return completion;
    };
    stopQueueOriginal = reinterpret_cast<uintptr_t>(+[](void*, UInt32 channel) {
        calls.push_back(100 + channel);
        nativeGated = workLoop.held;
        return nativeResult;
    });
    const auto expect = [&](void* target, UInt32 channel, std::vector<UInt32> expected) {
        calls.clear();
        assert(stopQueue(target, channel) == nativeResult);
        assert(calls == expected);
        assert(!workLoop.references && !accelerator.object.references);
        for (const auto& targetChannel : channels) { assert(!targetChannel.references); }
    };
    expect(&other, 8, {108});
    expect(&engine, 12, {112});
    assert(workLoop.entered == 0);
    engine.users[0] = 0;
    expect(&engine, 8, {108});
    engine.users[0] = 2;
    advances = 1;
    expect(&engine, 8, {5, 108});
    assert(nativeGated && !advances);
    channels[0].stamp = 5;
    engine.users[0] = 1;
    engine.enabled = 0;
    expect(&engine, 8, {108});
    engine.enabled = 1;
    expect(&engine, 8, {5, 108});
    assert(nativeGated);
    expect(&engine, 10, {13, 21, 110});
    expect(&engine, 9, {13, 21, 109});
    workLoop.busy = true;
    expect(&engine, 8, {108});
    workLoop.busy = false;
    channels[1].tag = 3;
    expect(&engine, 9, {109});
    channels[1].tag = 2;
    completion = false;
    nativeResult = false;
    expect(&engine, 8, {5, 108});
    assert(!nativeGated);
    completion = true;
    advances = 1;
    expect(&engine, 8, {5, 6, 108});
    assert(nativeGated);
    advances = 4;
    expect(&engine, 8, {6, 7, 8, 9, 108});
    assert(!nativeGated);
    compete = true;
    expect(&engine, 8, {10, 108});
    compete = false;
    workLoop.busy = false;
    assert(!workLoop.held && workLoop.entered == workLoop.left);
    callerGated = workLoop.held = true;
    expect(&engine, 8, {10, 108});
    assert(workLoop.held && workLoop.entered == workLoop.left);
    workLoop.held = callerGated = false;
    wait6000Original = reinterpret_cast<uintptr_t>(+[](void*, UInt32) { return false; });
    wait5000 = +[](void*, UInt32 stamp) { return stamp == 5; };
    assert(waitForTimestampBridge(&channels[0], 5) && waitBridgeCalls == 1);
    assert(!waitForTimestampBridge(&accelerator.object, 5) && waitBridgeCalls == 1);
    assert(!waitForTimestampBridge(nullptr, 5) && waitBridgeCalls == 1);
    VCN::enabled = false;
    assert(!waitForTimestampBridge(&channels[0], 5) && waitBridgeCalls == 1);
    puts("PASS VCN drain order, engine scope, multi-user snapshot, bounded final-user retry, gate contention and timestamp bridge");
    NATIVE
}
'''


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--native', action='store_true')
    parser.add_argument('--root', action='append', type=Path, default=[])
    args = parser.parse_args()
    stubs = WORK / 'stubs'
    (stubs / 'IOKit').mkdir(parents=True, exist_ok=True)
    (stubs / 'libkern').mkdir(exist_ok=True)
    (stubs / 'IOKit/IOTypes.h').write_text(
        '#pragma once\n#include <cstdint>\nusing UInt8=uint8_t;using UInt32=uint32_t;using SInt32=int32_t;\n')
    (stubs / 'libkern/libkern.h').write_text('#pragma once\n#include <cstring>\n')
    source = (ROOT / 'NootedRed/VCN.cpp').read_text()
    start = source.index('    struct QueueWorkLoop :')
    code = source[start:source.index('    void prepareDrainWorkLoop(', start)]
    code = '\n'.join(function(source, name) for name in ('OSMetaClassBase* nativeCast(', 'bool waitForTimestampBridge(')) + '\n' + code
    roots = args.root + ([Path('/')] if args.native else [])
    native = ''.join(native_test(driver('AMDRadeonX5000', root), driver('AMDRadeonX6000', root), root.name or 'local')
                     for root in roots)
    cpp = WORK / 'test.cpp'
    cpp.write_text(HARNESS.replace('FUNCTIONS', code).replace('NATIVE', native))
    exe = WORK / 'test'
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I'+str(stubs), '-I'+str(ROOT / 'NootedRed'), str(cpp),
                    '-o', str(exe)], check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == '__main__':
    main()
