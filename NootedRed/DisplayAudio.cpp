// 外接音频端点修正，参考 HiMetre 提交的 NootedRed PR #23。
#include <DisplayAudio.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOLocks.h>
#include <NRed.hpp>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>

namespace DisplayAudio
{
    UInt32 property(IOService* fb, const char* key)
    {
        UInt32 value = Invalid;
        auto* object = fb->copyProperty(key);
        if (!object) { return value; }
        if (const auto* number = OSDynamicCast(OSNumber, object)) { value = number->unsigned32BitValue(); }
        else if (const auto* data = OSDynamicCast(OSData, object); data && data->getLength() == sizeof(value)) {
            memcpy(&value, data->getBytesNoCopy(), sizeof(value));
        }
        object->release();
        return value;
    }

    bool owned(IOService* fb)
    {
        for (auto* provider = fb->getProvider(); provider; provider = provider->getProvider()) {
            if (NRed::singleton().ownsIGPU(provider)) { return true; }
        }
        return false;
    }
}

namespace
{
    using namespace DisplayAudio;
    Layout layout{};
    mach_vm_address_t originalMap{}, originalReport{};
    IOLock* lock{};
    bool enabled{};
    const void* core{};

    struct Port
    {
        UInt64 registryID{};
        UInt32 native{Invalid}, assigned{Invalid}, published{Invalid};
    };
    Port ports[Ports];

    // 首次报告可能晚于 DC 分配。此时只暂存分配结果，归属核实前不修改流或设备属性。
    const void* pendingCore{};
    UInt32 pending[Ports];
    UInt32 pendingMask{};

    void publish(IOService* fb, UInt32 index)
    {
        auto& port = ports[index];
        const auto target = port.assigned == Invalid ? port.native : port.assigned;
        const auto connector = property(fb, "connector-type");
        if (target >= Ports || target == port.published || port.registryID != fb->getRegistryEntryID()
            || fb->isInactive() || property(fb, "port-number") != index || connector == Invalid || connector == 2
            || layout.pin(property(fb, "audio-codec-info")) != port.published) { return; }
        if (fb->setProperty("audio-codec-info", &layout.pins[target], sizeof(UInt32))) { port.published = target; }
    }

    IOReturn report(IOService* fb)
    {
        const auto result = FunctionCast(report, originalReport)(fb);
        if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) || result != kIOReturnSuccess || !fb || !owned(fb)) {
            return result;
        }
        const auto* dc = layout.displayCore(fb);
        if (!dc) { return result; }
        const auto id = fb->getRegistryEntryID();
        const auto index = property(fb, "port-number");
        const auto native = layout.pin(property(fb, "audio-codec-info"));
        const auto connector = property(fb, "connector-type");
        IOLockLock(lock);
        if (dc != core) {
            core = dc;
            for (UInt32 i = 0; i < Ports; ++i) {
                ports[i] = {};
                if (dc == pendingCore && (pendingMask & (1U << i))) { ports[i].assigned = pending[i]; }
            }
            pendingMask = 0;
            pendingCore = nullptr;
        }
        const bool valid = id && index < Ports && native < Ports && connector != Invalid && connector != 2;
        for (auto& port : ports) {
            if (port.registryID == id && (!valid || &port != &ports[index])) { port = {}; }
        }
        if (valid) {
            auto& port = ports[index];
            if (port.registryID && port.registryID != id) { port = {}; }
            port.registryID = id;
            port.native = port.published = native;
            publish(fb, index);
        }
        IOLockUnlock(lock);
        return result;
    }

    UInt32 mapResources(const void* dc, void* context, UInt8* stream)
    {
        auto original = FunctionCast(mapResources, originalMap);
        if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) || !dc || !context || !stream) {
            return original(dc, context, stream);
        }
        IOLockLock(lock);
        const bool ours = dc == core;
        IOLockUnlock(lock);
        if (!layout.external(stream)) { return original(dc, context, stream); }

        Fallback fallback{};
        const bool changed = ours && fallback.prepare(layout, stream);
        const auto result = original(dc, context, stream);
        UInt32 index, audio;
        if (result != 1 || !layout.assigned(dc, context, stream, index, audio)) {
            if (changed) { fallback.restore(layout, stream); }
            return result;
        }
        if (changed && audio == Invalid) { fallback.restore(layout, stream); }

        IOLockLock(lock);
        auto& port = ports[index];
        const auto id = dc == core ? port.registryID : 0;
        if (dc == core) { port.assigned = audio; }
        else {
            if (pendingCore != dc) { pendingMask = 0; }
            pendingCore = dc;
            pending[index] = audio;
            pendingMask |= 1U << index;
        }
        const bool update = id && (audio == Invalid ? port.native : audio) != port.published;
        IOLockUnlock(lock);
        if (!update) { return result; }

        // 按注册表 ID 临时持有 framebuffer，避免热拔插后访问已释放对象。
        auto* match = IOService::registryEntryIDMatching(id);
        if (!match) { return result; }
        auto* fb = IOService::copyMatchingService(match);
        match->release();
        if (fb) {
            IOLockLock(lock);
            if (core == dc && port.registryID == id) { publish(fb, index); }
            IOLockUnlock(lock);
            fb->release();
        }
        return result;
    }
}

void DisplayAudio::install(const RadeonImage::Resolver& resolver, UInt32 major, bool disabled)
{
    auto& red = NRed::singleton();
    red.setProp32("NRedAudioFix", 0);
    if (disabled || major < 23 || major > 25) { return; }
    auto* map = resolve(resolver, layout);
    if (!map || !(lock = IOLockAlloc())) { return; }
    KernelPatcher::RouteRequest routes[] = {{Report, report, originalReport}, {nullptr, mapResources, originalMap}};
    routes[1].from = reinterpret_cast<mach_vm_address_t>(map);
    if (!resolver.patcher.routeMultiple(resolver.id, routes, 2, resolver.image.start, resolver.image.size)) {
        resolver.patcher.clearError();
        IOLockFree(lock);
        lock = nullptr;
        return;
    }
    __atomic_store_n(&enabled, true, __ATOMIC_RELEASE);
    red.setProp32("NRedAudioFix", 2);
}

// -fapple-kext 下两个回调须在同一编译单元中共享端口状态。
#include <HDMIWake.hpp>
