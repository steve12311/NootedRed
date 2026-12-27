#pragma once
#include <DisplayAudio.hpp>
#include <GPUDriversAMD/DC/SignalTypes.hpp>
#include <IOKit/IOLocks.h>
#include <IOKit/IOTimerEventSource.h>
#include <NRed.hpp>
#include <UMA.hpp>
#include <kern/clock.h>

namespace HDMIWake
{
    constexpr char Wake[] = "__ZN34AMDRadeonX6000_AmdRadeonController4wakeEv";
    constexpr char Timer[] =
        "__ZN34AMDRadeonX6000_AmdHotplugInterrupt23delayedInterruptHandlerEP8OSObjectP18IOTimerEventSource";
    constexpr char Deferred[] =
        "__ZN34AMDRadeonX6000_AmdHotplugInterrupt24deferredInterruptHandlerEP8OSObjectP22IOInterruptEventSourcei";

    inline IOReturn (*originalWake)(IOService*){};
    inline void (*originalHandler)(OSObject*, OSObject*, int){};
    inline UInt8 (*linkCount)(IOService*){};
    inline void* (*getLink)(IOService*, UInt8){};
    inline bool (*connected)(void*){};
    inline UInt32 (*signalType)(void*){};
    inline OSObject* (*interrupt)(void*){};

    inline bool ready{};
    inline IOLock* guard{};
    // 只比较驱动所持中断对象的身份，不在回调之外解引用。
    inline OSObject* pending[DisplayAudio::Ports]{};
    inline UInt64 deadline{};
    inline UInt32 delays{};

    inline IOReturn wake(IOService* controller)
    {
        if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) { return originalWake(controller); }
        auto& red = NRed::singleton();
        auto* provider = controller->getProvider();
        while (provider && !red.ownsIGPU(provider)) { provider = provider->getProvider(); }
        if (!provider) { return originalWake(controller); }

        OSObject* sources[DisplayAudio::Ports]{};
        UInt32 mask = 0;
        const auto count = linkCount(controller);
        for (UInt8 i = 0; i < count && i < DisplayAudio::Ports; ++i) {
            auto* link = getLink(controller, i);
            if (link && connected(link) && signalType(link) == SIGNAL_TYPE_HDMI_TYPE_A) {
                sources[i] = interrupt(link);
                if (sources[i]) { mask |= 1U << i; }
            }
        }

        IOLockLock(guard);
        memcpy(pending, sources, sizeof(pending));
        // issue #26 的 DarkWake 到 FullWake 间隔为 8 至 21 秒。
        if (mask) { clock_interval_to_deadline(30, 1000000000U, &deadline); }
        else { deadline = 0; }
        IOLockUnlock(guard);

        // 原生 wake 会恢复中断，首次 HPD 可能早于它返回。
        const auto result = originalWake(controller);
        if (result != kIOReturnSuccess) {
            IOLockLock(guard);
            deadline = 0;
            IOLockUnlock(guard);
            mask = 0;
        }
        red.setProp32("NRedHDMIWakeArmed", mask);
        return result;
    }

    inline void handler(OSObject* owner, OSObject* sender, int count)
    {
        if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) { return originalHandler(owner, sender, count); }
        auto* timer = OSDynamicCast(IOTimerEventSource, sender);
        if (owner && timer) {
            bool defer = false;
            IOLockLock(guard);
            if (deadline && mach_absolute_time() < deadline) {
                for (auto& source : pending) {
                    if (source == owner) {
                        source = nullptr;
                        defer = true;
                    }
                }
            }
            IOLockUnlock(guard);

            // #26 的两组重连间隔约为 2.9 秒和 3.6 秒。只在 UMA 路由生效时延长合并窗口。
            if (defer && timer->setTimeoutMS(UMA::kernelReady() ? 4500 : 3200) == kIOReturnSuccess) {
                NRed::singleton().setProp32("NRedHDMIWakeDelays", __atomic_add_fetch(&delays, 1, __ATOMIC_RELAXED));
                return;
            }
        }
        originalHandler(owner, sender, count);
    }

    inline bool resolve(const RadeonImage::Resolver& r)
    {
        // 定时器入口只有 10 字节。确认它保留 owner 和 sender 并尾调用公共处理函数。
        const auto timer = r.method(Timer, 10);
        const auto deferred = r.method(Deferred, 16);
        const auto resume = r.method(Wake, 24);
        RadeonImage::Window image{reinterpret_cast<UInt8*>(r.image.start), r.image.size};
        if (timer.size != 10 || memcmp(timer.data, "\x55\x48\x89\xE5\x5D\xE9", 6)
            || !deferred.data || image.relative(timer.data + 6) != deferred.data
            || !deferred.find("\x55\x48\x89\xE5\x41\x57\x41\x56\x41\x54\x53\x48\x83\xEC\x30")
            || !resume.find("\x55\x48\x89\xE5\x41\x56\x53\x48\x83\xEC\x10\x45\x31\xF6")) { return false; }

        linkCount = reinterpret_cast<decltype(linkCount)>(
            r.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController11getNumLinksEv"));
        getLink = reinterpret_cast<decltype(getLink)>(r.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController7getLinkEh"));
        connected = reinterpret_cast<decltype(connected)>(r.symbol("__ZNK22AMDRadeonX6000_AmdLink11isConnectedEv"));
        signalType = reinterpret_cast<decltype(signalType)>(r.symbol("__ZNK22AMDRadeonX6000_AmdLink18getConnectedSignalEv"));
        interrupt = reinterpret_cast<decltype(interrupt)>(r.symbol("__ZNK22AMDRadeonX6000_AmdLink15getHpdInterruptEv"));
        return linkCount && getLink && connected && signalType && interrupt;
    }

    inline bool install(const RadeonImage::Resolver& r)
    {
        if (!resolve(r) || !(guard = IOLockAlloc())) { return false; }
        KernelPatcher::RouteRequest routes[] = {{Deferred, handler, originalHandler}, {Wake, wake, originalWake}};
        if (r.patcher.routeMultipleLong(r.id, routes, 2, r.image.start, r.image.size) && originalHandler && originalWake) {
            NRed::singleton().setProp32("NRedHDMIWakeDelays", 0);
            __atomic_store_n(&ready, true, __ATOMIC_RELEASE);
            return true;
        }
        r.patcher.clearError();
        IOLockFree(guard);
        guard = nullptr;
        return false;
    }
}
