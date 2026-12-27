#pragma once
#include <DisplayAudio.hpp>
#include <GPUDriversAMD/DC/SignalTypes.hpp>
#include <IOKit/IOLocks.h>
#include <IOKit/graphics/IOFramebuffer.h>
#include <NRed.hpp>
#include <kern/clock.h>
#include <kern/thread_call.h>

namespace HDMIWake
{
    constexpr char Wake[] = "__ZN34AMDRadeonX6000_AmdRadeonController4wakeEv";
    constexpr char Matched[] = "__ZN21AppleGFXHDAController17gfxMatchedHandlerEPvP9IOServiceP10IONotifier";
    constexpr char Terminated[] = "__ZN21AppleGFXHDAController20gfxTerminatedHandlerEPvP9IOServiceP10IONotifier";
    constexpr char Gate[] = "__ZN21AppleGFXHDAController20framebufferEventGateEPvP13IOFramebufferiS0_";
    constexpr char Handler[] = "__ZN21AppleGFXHDAController23framebufferEventHandlerEPvP13IOFramebufferiS0_";
    constexpr char Send[] = "__ZN21AppleGFXHDAController16readyToSendFBMsgEv";

    inline IOReturn (*originalWake)(IOService*){};
    inline UInt8 (*linkCount)(IOService*){};
    inline void* (*getLink)(IOService*, UInt8){};
    inline bool (*connected)(void*){};
    inline UInt32 (*signalType)(void*){};
    inline void (*originalMatch)(IOService*, void*, IOService*, void*){};
    inline IOReturn (*gate)(IOService*, void*, IOService*, int, void*){};
    inline void (*send)(IOService*){};
    inline bool audioReady{};
    inline UInt64 lastDisplay[DisplayAudio::Ports]{};
    inline UInt32 armed{}, generation{}, checks{}, drains{}, replays{}, restored{}, timeouts{};

    inline IOReturn wake(IOService* controller)
    {
        if (!DisplayAudio::owned(controller)) { return originalWake(controller); }
        __atomic_store_n(&armed, 0, __ATOMIC_RELEASE);
        __atomic_add_fetch(&generation, 1, __ATOMIC_ACQ_REL);
        for (auto& id : lastDisplay) { __atomic_store_n(&id, 0, __ATOMIC_RELEASE); }
        UInt32 mask = 0;
        const auto count = linkCount(controller);
        for (UInt8 i = 0; i < count && i < DisplayAudio::Ports; ++i) {
            auto* link = getLink(controller, i);
            if (link && connected(link) && signalType(link) == SIGNAL_TYPE_HDMI_TYPE_A) { mask |= 1U << i; }
        }
        __atomic_store_n(&armed, mask, __ATOMIC_RELEASE);
        const auto result = originalWake(controller);
        if (result != kIOReturnSuccess) {
            mask = 0;
            __atomic_store_n(&armed, 0, __ATOMIC_RELEASE);
        }
        NRed::singleton().setProp32("NRedHDMIWakeArmed", mask);
        return result;
    }

    // Sequoia 的 HDAGFXHeadAssociationStruct 和消息队列，仅在 resolveAudio 核验后读取。
    constexpr size_t Heads = 0xF08, Stride = 0x1A8, HeadsEnd = Heads + 8 * Stride, Pins = 0x147;
    constexpr size_t Queue = 0xEB8, QueueLock = 0xEC8, Ready = 0xED0;
    static_assert(HeadsEnd == 0x1C48);
    constexpr size_t HeadLock = HeadsEnd + 2 * sizeof(void*);

    inline void count(const char* key, UInt32& value)
    {
        NRed::singleton().setProp32(key, __atomic_add_fetch(&value, 1, __ATOMIC_RELAXED));
    }

    struct Check
    {
        IOService *controller, *display, *fb;
        UInt32 epoch, port, selector, attempts;
        bool drained, replayed;
        thread_call_t call;

        enum class State { Gone, Missing, Assigned, Bound };

        State association()
        {
            auto* lock = RadeonImage::read<IORecursiveLock*>(controller, HeadLock);
            if (!lock) { return State::Gone; }
            State state = State::Gone;
            IORecursiveLockLock(lock);
            for (size_t i = Heads; i < HeadsEnd; i += Stride) {
                if (RadeonImage::read<IOService*>(controller, i + 16) != display
                    || RadeonImage::read<IOService*>(controller, i) != fb
                    || !RadeonImage::read<void*>(controller, i + 8)) { continue; }
                const auto key = RadeonImage::read<UInt32>(controller, i + 0x28);
                if (!key || (selector && selector != key)) { break; }
                selector = key;
                if (RadeonImage::read<void*>(controller, i + 24)) { state = State::Bound; }
                else if (RadeonImage::read<UInt16>(controller, i + Pins)) { state = State::Assigned; }
                else { state = State::Missing; }
                break;
            }
            IORecursiveLockUnlock(lock);
            return state;
        }

        bool inspect()
        {
            if (controller->isInactive() || display->isInactive() || fb->isInactive()
                || epoch != __atomic_load_n(&generation, __ATOMIC_ACQUIRE)
                || !(__atomic_load_n(&armed, __ATOMIC_ACQUIRE) & (1U << port))
                || DisplayAudio::property(fb, "port-number") != port) { return false; }
            const auto state = association();
            if (state == State::Gone) { return false; }
            if (state == State::Bound) {
                if (drained || replayed) { count("NRedHDMIWakeRestored", restored); }
                return false;
            }
            // 引擎的创建晚于端点分配，期间不能再次提交模式通知。
            if (state == State::Assigned || replayed) { return true; }
            if (controller->getPowerState() != 2 || RadeonImage::read<UInt8>(controller, Ready) != 1
                || DisplayAudio::property(fb, "av-signal-type") != 8) { return true; }
            const auto codec = DisplayAudio::property(fb, "audio-codec-info");
            const auto pin = codec >> 16;
            if ((codec & 0xFFFF) != 0x100 || pin < 3 || pin > 13 || !(pin & 1)) { return true; }

            auto* lock = RadeonImage::read<IOLock*>(controller, QueueLock);
            if (!lock) { return false; }
            IOLockLock(lock);
            const bool pending = RadeonImage::read<void*>(controller, Queue)
                != reinterpret_cast<UInt8*>(controller) + Queue;
            IOLockUnlock(lock);

            // 供电恢复前入队的通知可能没有触发工作线程。优先让原生队列完成已有工作。
            if (association() != State::Missing || controller->getPowerState() != 2
                || RadeonImage::read<UInt8>(controller, Ready) != 1
                || epoch != __atomic_load_n(&generation, __ATOMIC_ACQUIRE)) { return true; }
            if (pending && !drained) {
                drained = true;
                send(controller);
                count("NRedHDMIWakeDrains", drains);
            }
            else if (!pending) {
                replayed = true;
                auto* ref = reinterpret_cast<void*>(static_cast<uintptr_t>(selector));
                if (gate(controller, ref, fb, kIOFBNotifyDisplayModeDidChange, nullptr) != kIOReturnSuccess) {
                    NRed::singleton().setProp32("NRedHDMIWakeReplayFailed", 1);
                    return false;
                }
                count("NRedHDMIWakeReplays", replays);
            }
            return true;
        }

        void schedule()
        {
            UInt64 deadline;
            clock_interval_to_deadline(100, 1000000U, &deadline);
            thread_call_enter_delayed(call, deadline);
        }

        static void run(thread_call_param_t arg, thread_call_param_t)
        {
            auto* job = static_cast<Check*>(arg);
            if (job->inspect()) {
                if (++job->attempts < 20) { return job->schedule(); }
                count("NRedHDMIWakeTimeouts", timeouts);
            }
            job->fb->release();
            job->display->release();
            job->controller->release();
            thread_call_free(job->call);
            IOFree(job, sizeof(Check));
        }
    };

    inline void matched(IOService* controller, void* ref, IOService* display, void* notifier)
    {
        originalMatch(controller, ref, display, notifier);
        if (!__atomic_load_n(&audioReady, __ATOMIC_ACQUIRE) || !display || display->isInactive()
            || !controller->getProperty("NootedRedGFXHDA")) { return; }
        const auto epoch = __atomic_load_n(&generation, __ATOMIC_ACQUIRE);
        const auto mask = __atomic_load_n(&armed, __ATOMIC_ACQUIRE);
        if (!mask) { return; }
        for (auto* fb = display->getProvider(); fb; fb = fb->getProvider()) {
            const auto port = DisplayAudio::property(fb, "port-number");
            if (port >= DisplayAudio::Ports || !(mask & (1U << port)) || !DisplayAudio::owned(fb)) { continue; }
            Check check{controller, display, fb, epoch, port, 0, 0, false, false, nullptr};
            const auto state = check.association();
            if (state == Check::State::Gone) { continue; }
            if (state != Check::State::Missing) { return; }
            const auto id = display->getRegistryEntryID();
            if (!id || __atomic_load_n(&lastDisplay[port], __ATOMIC_ACQUIRE) == id) { return; }
            auto* job = static_cast<Check*>(IOMalloc(sizeof(Check)));
            if (!job) { return; }
            *job = check;
            job->call = thread_call_allocate_with_options(Check::run, job, THREAD_CALL_PRIORITY_KERNEL,
                                                           THREAD_CALL_OPTIONS_ONCE);
            if (!job->call || __atomic_exchange_n(&lastDisplay[port], id, __ATOMIC_ACQ_REL) == id) {
                if (job->call) { thread_call_free(job->call); }
                IOFree(job, sizeof(Check));
                return;
            }
            controller->retain();
            display->retain();
            fb->retain();
            count("NRedHDMIWakeChecks", checks);
            return job->schedule();
        }
    }

    inline bool resolveAudio(const RadeonImage::Resolver& r)
    {
        const auto match = r.method(Matched, 0x800);
        const auto term = r.method(Terminated, 0x500);
        const auto event = r.method(Handler, 0x2000);
        const auto dispatch = r.method(Gate);
        const auto start = r.method(Send);
        // 同时核对匹配、解绑和模式通知使用的关联表、锁和端点字段。
        if (!match.data || match.size < 17
            || memcmp(match.data, "\x55\x48\x89\xE5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xEC\x68", 17)
            || !RadeonImage::match(match, "\xB9\x08\x0F\0\0\x49\xC7\xC5????\xBB????\x45\x31\xF6"
                                          "\xB8\xA8\x01\0\0\x49\x83\x7C\x0C\x10\0")
            || !match.find("\x49\x89\x44\x0C\x10\x45\x89\x74\x0C\x2C\x49\xC7\x44\x0C\x18\0\0\0\0")
            || !match.find("\x4D\x89\x74\x04\x08\x49\x8B\xBC\x24\x58\x1C\0\0")
            || !term.find("\x66\x41\xC7\x85\x47\x01\0\0\0\0\x49\x8B\xBC\x24\x58\x1C\0\0")
            || !term.find("\x41\x80\xBD\x48\x01\0\0\0") || !term.find("\x41\x80\xBD\x47\x01\0\0\0")
            || !event.find("\x4C\x8D\xA0\x08\x0F\0\0\x45\x39\x7C\x24\x28\x75\x18\x49\x8B\x04\x24")
            || !event.find("\x49\x81\xC4\xA8\x01\0\0\x49\x83\xFE\x08")
            || !RadeonImage::match(event, "\x45\x88\xB4\x24\x47\x01\0\0\x4C\x8B\xB5????\x44\x89\xBD????"
                                          "\x45\x88\xBC\x24\x48\x01\0\0")) { return false; }

        // 入队和启动工作线程必须使用同一条消息队列及就绪标记。
        if (!RadeonImage::match(dispatch, "\x49\x8B\xBE\xC8\x0E\0\0\xE8????\x49\x8D\xBE\xB8\x0E\0\0\x49\x8B\x86\xC0\x0E\0\0")
            || !RadeonImage::match(dispatch, "\x41\x80\xBE\xD0\x0E\0\0\0\xBB\0\0\0\0\x74?\x4C\x89\xF7\xE8????\x83\xF8\x02")
            || !dispatch.find("\x49\x8B\xBE\xE0\0\0\0\x31\xDB\x31\xF6\xE8")
            || !start.find("\x48\x8B\xBB\xE0\0\0\0\x31\xF6\xE8")
            || !start.find("\xC6\x83\xD0\x0E\0\0\x01")) { return false; }
        const auto registration = r.symbol("__ZN21AppleGFXHDAController31registerFramebufferNotificationEP13IOFramebufferj");
        RadeonImage::Window image{reinterpret_cast<UInt8*>(r.image.start), r.image.size};
        auto* code = reinterpret_cast<UInt8*>(registration);
        if (!image.covers(code, 17) || memcmp(code + 8, "\x89\xD1\x48\x8D\x15", 5)
            || image.relative(code + 13) != dispatch.data) { return false; }
        gate = reinterpret_cast<decltype(gate)>(dispatch.data);
        send = reinterpret_cast<decltype(send)>(start.data);
        return true;
    }

    bool installAudio(const RadeonImage::Resolver& r)
    {
        if (!resolveAudio(r)) { return false; }
        KernelPatcher::RouteRequest route{Matched, matched, originalMatch};
        if (!r.patcher.routeMultipleLong(r.id, &route, 1, r.image.start, r.image.size) || !originalMatch) {
            r.patcher.clearError();
            return false;
        }
        auto& red = NRed::singleton();
        red.setProp32("NRedHDMIWakeChecks", 0);
        red.setProp32("NRedHDMIWakeDrains", 0);
        red.setProp32("NRedHDMIWakeReplays", 0);
        red.setProp32("NRedHDMIWakeRestored", 0);
        red.setProp32("NRedHDMIWakeTimeouts", 0);
        __atomic_store_n(&audioReady, true, __ATOMIC_RELEASE);
        return true;
    }

    bool install(const RadeonImage::Resolver& r)
    {
        if (!r.method(Wake, 24).find("\x55\x48\x89\xE5\x41\x56\x53\x48\x83\xEC\x10\x45\x31\xF6")) { return false; }
        linkCount = reinterpret_cast<decltype(linkCount)>(
            r.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController11getNumLinksEv"));
        getLink = reinterpret_cast<decltype(getLink)>(r.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController7getLinkEh"));
        connected = reinterpret_cast<decltype(connected)>(r.symbol("__ZNK22AMDRadeonX6000_AmdLink11isConnectedEv"));
        signalType = reinterpret_cast<decltype(signalType)>(r.symbol("__ZNK22AMDRadeonX6000_AmdLink18getConnectedSignalEv"));
        if (!linkCount || !getLink || !connected || !signalType) { return false; }
        KernelPatcher::RouteRequest route{Wake, wake, originalWake};
        if (r.patcher.routeMultipleLong(r.id, &route, 1, r.image.start, r.image.size) && originalWake) { return true; }
        r.patcher.clearError();
        return false;
    }
}
