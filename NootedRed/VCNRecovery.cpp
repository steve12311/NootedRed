#include <Headers/kern_util.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <VCNKernelData.hpp>
#include <VCNQueueLayout.hpp>
#include <VCNRecovery.hpp>
#include <kern/clock.h>
#include <libkern/c++/OSMetaClass.h>
#include <mach/mach_time.h>

namespace
{
    using Address = mach_vm_address_t;
    using Reset = bool (*)(void*, UInt32, UInt32*);
    using Interrupt = bool (*)(void*);
    using Commit = UInt32 (*)(void*, void*);
    using QueueAction = bool (*)(void*, UInt32);
    using SuspendAction = void (*)(void*, bool);
    constexpr UInt32 Channels = 3;
    constexpr UInt32 Rejected = ~UInt32{0};
    constexpr UInt32 MMHubID = 1;
    constexpr UInt32 SkipIB = 0x02;
    constexpr UInt32 Replay = 0x20;
    struct EngineLayout
    {
        VCNQueueLayout::Layout stop;
        UInt32 hardware, rings, channels, queues;
        bool operator==(const EngineLayout&) const = default;
    };

    void* groupEngine{nullptr};
    void* replayEngine{nullptr};
    RadeonImage hwLibs{};
    Reset stopRing{nullptr};
    Interrupt enableInterrupt{nullptr};
    QueueAction restartQueue{nullptr}, releaseQueue{nullptr};
    SuspendAction suspendResume{nullptr};
    Commit decode{nullptr}, encode{nullptr};
    EngineLayout layout{};
    bool resetting{false}, replayFlagsVerified{false};
    bool decodeDeferred{false}, suspending{false};
    UInt64 groupReplayDeadline[Channels]{};
    UInt32 groupReplays{0};
    UInt32 resets{}, groups{}, failures{}, irqFailures{}, faults{}, cleared{}, replays{}, replayFailures{};
    UInt32 decodeReplays{}, encodeReplays{}, decodeDeferrals{}, decodeReuses{}, decodeFlushes{}, decodeFlushFailures{};

    template<typename T>
    T field(const void* object, size_t offset)
    {
        T value;
        memcpy(&value, static_cast<const UInt8*>(object) + offset, sizeof(value));
        return value;
    }

    template<size_t N>
    bool matches(const UInt8* code, const char (&bytes)[N])
    {
        return !memcmp(code, bytes, N - 1);
    }

    void count(const char* key, UInt32& counter)
    {
        NRed::singleton().setProp32(key, __atomic_add_fetch(&counter, 1U, __ATOMIC_RELAXED));
    }

    void clearGroupReplay()
    {
        for (auto& deadline : groupReplayDeadline) { __atomic_store_n(&deadline, 0, __ATOMIC_RELEASE); }
    }

    struct Fault
    {
        UInt64 address;
        UInt32 vmid;
        UInt32 access;
        UInt32 client;
        UInt32 status;
    };
    static_assert(sizeof(Fault) == 0x18 && __builtin_offsetof(Fault, status) == 0x14);
    void* (*getVMM)(void*){nullptr};
    bool (*readFault)(void*, UInt32, Fault*){nullptr};
    void (*clearFault)(void*, UInt32){nullptr};

    void* captureFault(void* engine, Fault& fault)
    {
        auto* hardware = field<void*>(engine, layout.hardware);
        if (!hardware || !getVMM || !readFault || !clearFault) { return nullptr; }
        auto* vmm = getVMM(hardware);
        if (!vmm || !readFault(vmm, MMHubID, &fault)) { return nullptr; }
        count("NRedVCNFaultCount", faults);
        auto& red = NRed::singleton();
        red.setProp32("NRedVCNFaultVMID", fault.vmid);
        red.setProp32("NRedVCNFaultClient", fault.client);
        red.setProp32("NRedVCNFaultStatus", fault.status);
        return vmm;
    }

    // decUsers 控制解码队列，encUsers 同时控制普通编码和低延迟编码。
    UInt32 activeQueues(void* engine)
    {
        if (field<UInt8>(engine, layout.stop.enabled) != 1) { return 0; }
        const auto dec = field<UInt32>(engine, layout.stop.users[0]);
        const auto enc = field<UInt32>(engine, layout.stop.users[1]);
        return (dec ? 1U : 0U) | (enc ? 6U : 0U);
    }

    bool flushDeferredDecode(void* engine)
    {
        if (!__atomic_exchange_n(&decodeDeferred, false, __ATOMIC_ACQ_REL)) { return true; }
        const bool ok = releaseQueue(engine, VCNQueueLayout::DecodeChannel);
        if (ok) { count("NRedVCNDecStopFlushed", decodeFlushes); }
        else { count("NRedVCNDecStopFlushFailed", decodeFlushFailures); }
        return ok;
    }

    bool initHardwareHook(void* engine, UInt32 channel)
    {
        if (engine == __atomic_load_n(&groupEngine, __ATOMIC_ACQUIRE)
            && channel == VCNQueueLayout::DecodeChannel
            && field<UInt8>(engine, layout.stop.enabled) == 1
            && !__atomic_load_n(&suspending, __ATOMIC_ACQUIRE)
            && __atomic_exchange_n(&decodeDeferred, false, __ATOMIC_ACQ_REL)) {
            count("NRedVCNDecStartReused", decodeReuses);
            return true;
        }
        return restartQueue(engine, channel);
    }

    bool releaseHardwareHook(void* engine, UInt32 channel)
    {
        if (engine != __atomic_load_n(&groupEngine, __ATOMIC_ACQUIRE)) { return releaseQueue(engine, channel); }
        const auto decUsers = field<UInt32>(engine, layout.stop.users[0]);
        const auto encUsers = field<UInt32>(engine, layout.stop.users[1]);
        const auto duringSuspend = __atomic_load_n(&suspending, __ATOMIC_ACQUIRE);
        if (channel == VCNQueueLayout::DecodeChannel) {
            // 编码仍活跃时复位解码环会让 DPG 固件看到过期的读指针。
            if (!duringSuspend && field<UInt8>(engine, layout.stop.enabled) == 1 && !decUsers && encUsers) {
                if (!__atomic_exchange_n(&decodeDeferred, true, __ATOMIC_ACQ_REL)) {
                    count("NRedVCNDecStopDeferred", decodeDeferrals);
                }
                return true;
            }
            __atomic_store_n(&decodeDeferred, false, __ATOMIC_RELEASE);
        }
        const bool ok = releaseQueue(engine, channel);
        if (ok && channel == VCNQueueLayout::EncodeChannel + 1 && (duringSuspend || (!decUsers && !encUsers))) {
            return flushDeferredDecode(engine);
        }
        return ok;
    }

    void suspendResumeHook(void* engine, bool resume)
    {
        if (engine != __atomic_load_n(&groupEngine, __ATOMIC_ACQUIRE) || resume) {
            suspendResume(engine, resume);
            return;
        }
        __atomic_store_n(&suspending, true, __ATOMIC_RELEASE);
        if (!field<UInt32>(engine, layout.stop.users[1])) { flushDeferredDecode(engine); }
        suspendResume(engine, false);
        flushDeferredDecode(engine);
        __atomic_store_n(&suspending, false, __ATOMIC_RELEASE);
    }

    bool recover(void* engine, UInt32 primary, UInt32& mask)
    {
        const auto active = activeQueues(engine);
        const bool deferred = !(active & 1U) && __atomic_load_n(&decodeDeferred, __ATOMIC_ACQUIRE);
        const auto stopMask = active | (deferred ? 1U : 0U);
        UInt32 queues[Channels]{}, seen = 0;
        for (UInt32 ring = 0; ring < Channels; ++ring) {
            const auto queue = field<UInt32>(engine, layout.queues + ring * sizeof(Address));
            if (queue >= Channels || (seen & (1U << queue))) { return false; }
            seen |= 1U << queue;
            queues[ring] = queue;
            if ((stopMask & (1U << queue)) && (!field<void*>(engine, layout.rings + ring * sizeof(void*))
                || !field<void*>(engine, layout.channels + ring * sizeof(void*)))) { return false; }
        }
        if (!(active & (1U << queues[primary]))) { return false; }

        Fault before{};
        auto* vmm = captureFault(engine, before);
        UInt32 stopped = 0, combined = 0;
        bool ok = true;
        const auto stop = [&](UInt32 ring) {
            const auto bit = 1U << queues[ring];
            UInt32 affected = 0;
            const bool result = stopRing(engine, ring, &affected);
            // 原生 reset 在最后的 ring 重置前写入掩码。即使这一步失败，也要恢复已停的队列。
            if (affected) { stopped |= bit; }
            if (!result || !affected || (affected & combined)) { return false; }
            combined |= affected;
            return true;
        };
        for (UInt32 i = 0; i < Channels && ok; ++i) {
            const auto ring = (primary + i) % Channels;
            if (active & (1U << queues[ring])) { ok = stop(ring); }
        }
        if (ok && deferred) {
            // 已关闭的解码环最后停，避免在编码环仍运行时复位。
            for (UInt32 ring = 0; ring < Channels; ++ring) {
                if (queues[ring] != 0) { continue; }
                ok = stop(ring);
                if (stopped & 1U) { __atomic_store_n(&decodeDeferred, false, __ATOMIC_RELEASE); }
                break;
            }
        }
        ok = ok && stopped == stopMask && activeQueues(engine) == active;
        if (ok && vmm) {
            Fault current{};
            if (readFault(vmm, MMHubID, &current) && current.address == before.address
                && current.status == before.status && current.vmid == before.vmid && current.client == before.client) {
                clearFault(vmm, MMHubID);
                count("NRedVCNFaultCleared", cleared);
            }
        }

        // 仅重启已停止且仍有用户的队列。
        bool restarted = false;
        for (UInt32 q = 0; q < Channels; ++q) {
            if (!((stopped & active) & (1U << q))) { continue; }
            if (restartQueue(engine, VCNQueueLayout::DecodeChannel + q)) { restarted = true; }
            else { ok = false; }
        }
        if (restarted && !enableInterrupt(engine)) {
            count("NRedVCNResetIrqFailed", irqFailures);
            ok = false;
        }
        if (!ok || activeQueues(engine) != active) { return false; }
        if (active & (active - 1)) {
            if (__atomic_load_n(&replayFlagsVerified, __ATOMIC_ACQUIRE)
                && engine == __atomic_load_n(&replayEngine, __ATOMIC_ACQUIRE)) {
                UInt64 deadline;
                clock_interval_to_deadline(5, 1000000000U, &deadline);
                for (UInt32 queue = 0; queue < Channels; ++queue) {
                    if (active & (1U << queue)) {
                        __atomic_store_n(&groupReplayDeadline[queue], deadline, __ATOMIC_RELEASE);
                    }
                }
            }
            count("NRedVCNResetGroupCount", groups);
        }
        mask = combined;
        return true;
    }

    bool resetEngine(void* engine, UInt32 ring, UInt32* mask)
    {
        if (!engine || !mask) { return false; }
        if (engine != __atomic_load_n(&groupEngine, __ATOMIC_ACQUIRE) || ring >= Channels) {
            return stopRing(engine, ring, mask);
        }
        *mask = 0;
        if (__atomic_exchange_n(&resetting, true, __ATOMIC_ACQUIRE)) { return false; }
        clearGroupReplay();
        const bool ok = recover(engine, ring, *mask);
        __atomic_store_n(&resetting, false, __ATOMIC_RELEASE);
        count("NRedVCNResets", resets);
        if (!ok) { count("NRedVCNResetFailed", failures); }
        return ok;
    }

    bool resetABI(RadeonImage::Window reset, RadeonImage::Window irq, RadeonImage::Window init,
                  RadeonImage::Window stop, EngineLayout& checked)
    {
        auto* queues = reset.find("\x41\x89\xF6\x42\x8B\x8C\xF7");
        auto* instance = reset.find("\x43\x8B\x84\xF5");
        auto* rings = reset.find("\x4E\x8B\x7C\xF7");
        auto* channels = reset.find("\x4B\x8B\xBC\xF5");
        auto* hardware = reset.find("\x48\x8B\x07\xFF\x90\xC0\x02\0\0");
        auto* interrupt = irq.find("\x48\x8B\xBF");
        if (!reset.covers(queues, 16) || !reset.covers(instance, 8) || !reset.covers(rings, 8)
            || !reset.covers(channels, 17) || !hardware || hardware - reset.data < 4 || !irq.covers(interrupt, 48)
            || !matches(queues + 11, "\xB3\x01\x83\xF9\x0E") || !matches(rings + 5, "\x4D\x85\xFF")
            || !matches(hardware - 4, "\x49\x8B\x7D")
            || !matches(channels + 8, "\x48\x8B\x07\xFF\x90\x20\x01\0\0")
            || !matches(interrupt + 17, "\xFF\x90\xE8\x02\0\0\x84\xC0")
            || !matches(interrupt + 42, "\xFF\x90\x30\x03\0\0")
            || !init.find("\x41\xFF\x90\x18\x01\0\0\x85\xC0\x0F\x94\xC0")
            || !VCNQueueLayout::readStop(stop.data, stop.size, checked.stop)) { return false; }

        checked.hardware = hardware[-1];
        checked.rings = rings[4];
        checked.channels = field<UInt32>(channels, 4);
        checked.queues = field<UInt32>(queues, 7);
        const auto irqs = field<UInt32>(interrupt, 3);
        constexpr auto span = Channels * sizeof(Address);
        return checked.hardware > checked.stop.enabled && checked.hardware % sizeof(Address) == 0
            && checked.rings % sizeof(Address) == 0 && checked.hardware + sizeof(Address) <= checked.rings
            && checked.channels % sizeof(Address) == 0 && checked.rings + span <= checked.channels
            && checked.queues % sizeof(Address) == 0 && checked.channels + span <= checked.queues
            && field<UInt32>(instance, 4) == checked.queues + sizeof(UInt32)
            && checked.queues + span <= irqs && irqs + 4 * sizeof(Address) <= checked.stop.users[0];
    }

    bool keepAliveABI(RadeonImage::Window release, RadeonImage::Window init, RadeonImage::Window suspend,
                      const VCNQueueLayout::Layout& stop)
    {
        constexpr char Action[] = "\x55\x48\x89\xE5\x48\x8B\x87????\x8B\x97????\x4C\x8B\0\x48\x89\xC7";
        constexpr size_t Dispatch = sizeof(Action) - 1;
        const auto* body = RadeonImage::match(release, Action);
        if (body != release.data || !release.covers(body, Dispatch + 18) || !init.covers(init.data, Dispatch)
            || memcmp(body, init.data, Dispatch)
            || !matches(body + Dispatch, "\xB9\x01\0\0\0\x41\xFF\x90\x18\x01\0\0\x85\xC0\x0F\x94\xC0\x5D\xC3")) {
            return false;
        }

        const auto* dec = suspend.find("\x48\x8B\x03\x48\x89\xDF\xBE\x08\0\0\0\xFF\x90\xD8\x02\0\0");
        const auto* enc = suspend.find("\x48\x8B\x03\x48\x89\xDF\xBE\x09\0\0\0\xFF\x90\xD8\x02\0\0");
        const auto* llq = suspend.find("\x48\x8B\x03\x48\x89\xDF\xBE\x0A\0\0\0\xFF\x90\xD8\x02\0\0");
        return suspend.covers(suspend.data, 17)
            && matches(suspend.data, "\x55\x48\x89\xE5\x41\x56\x53\x48\x89\xFB\x8A\x47")
            && suspend.data[12] == stop.enabled && matches(suspend.data + 13, "\x85\xF6\x74\x6E")
            && dec && enc && llq && dec < enc && enc < llq;
    }

    bool installReset(const RadeonImage::Resolver& resolver, Address table, bool& keepAlive)
    {
        const auto reset = resolver.method("__ZN26AMDRadeonX6000_AMDHWEngine5resetE18_eAMD_HW_RING_TYPEPj");
        const auto irq = resolver.method("__ZN29AMDRadeonX6000_AMDVCNHWEngine24enableTimestampInterruptEv");
        const auto stop = resolver.method("__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel");
        const auto init = resolver.symbol("__ZN30AMDRadeonX6000_AMDVCN2HWEngine12initHardwareE21eAMDAccelVideoChannel");
        const auto release = resolver.symbol("__ZN30AMDRadeonX6000_AMDVCN2HWEngine15releaseHardwareE21eAMDAccelVideoChannel");
        const auto suspend = resolver.method("__ZN29AMDRadeonX6000_AMDVCNHWEngine21setSuspendResumeStateEb", 0x500);
        constexpr char guard[] = "\x83\xC6\xF8\x83\xFE\x02\x77\x27";
        constexpr char releaseGuard[] = "\x83\xC6\xF8\x83\xFE\x02\x77\x2A";
        if (!reset.data || !irq.data || !resolver.image.contains(init, sizeof(guard))
            || !matches(reinterpret_cast<const UInt8*>(init), guard)) { return false; }
        const auto action = resolver.image.method(init + sizeof(guard) - 1);
        const auto releaseAction = resolver.image.contains(release, sizeof(releaseGuard) - 1)
                && matches(reinterpret_cast<const UInt8*>(release), releaseGuard)
            ? resolver.image.method(release + sizeof(releaseGuard) - 1) : RadeonImage::Window{};
        const auto original = reinterpret_cast<Address>(reset.data);
        const auto suspendAddress = reinterpret_cast<Address>(suspend.data);
        auto* slot = resolver.image.slot(table, original);
        auto* initSlot = resolver.image.slot(table, init);
        auto* releaseSlot = releaseAction.data ? resolver.image.slot(table, release) : nullptr;
        auto* suspendSlot = suspend.data ? resolver.image.slot(table, suspendAddress) : nullptr;
        EngineLayout checked{};
        return resolver.install([&] {
            EngineLayout next{};
            if (!resetABI(reset, irq, action, stop, next) || (checked.hardware && checked != next)) { return false; }
            checked = next;
            keepAlive = initSlot && releaseSlot && suspendSlot && checked.stop.releaseSlot == 0x2D8
                && reinterpret_cast<Address>(initSlot) == table + 0x2D0
                && reinterpret_cast<Address>(releaseSlot) == table + checked.stop.releaseSlot
                && reinterpret_cast<Address>(suspendSlot) == table + 0x280
                && resolver.image.slot(table, release) == releaseSlot
                && resolver.image.slot(table, suspendAddress) == suspendSlot
                && matches(reinterpret_cast<const UInt8*>(release), releaseGuard)
                && keepAliveABI(releaseAction, action, suspend, checked.stop);
            return slot && initSlot && resolver.image.slot(table, original) == slot
                && resolver.image.slot(table, init) == initSlot
                && resolver.image.slot(table, reinterpret_cast<Address>(irq.data))
                && matches(reinterpret_cast<const UInt8*>(init), guard);
        }, [&] {
            layout = checked;
            stopRing = reinterpret_cast<Reset>(reset.data);
            enableInterrupt = reinterpret_cast<Interrupt>(irq.data);
            restartQueue = reinterpret_cast<decltype(restartQueue)>(init);
            *slot = reinterpret_cast<Address>(resetEngine);
            if (keepAlive) {
                releaseQueue = reinterpret_cast<QueueAction>(release);
                suspendResume = reinterpret_cast<SuspendAction>(suspendAddress);
                *initSlot = reinterpret_cast<Address>(initHardwareHook);
                *releaseSlot = reinterpret_cast<Address>(releaseHardwareHook);
                *suspendSlot = reinterpret_cast<Address>(suspendResumeHook);
            }
        });
    }

    struct ChannelLayout
    {
        UInt32 owner, stamp, length, source, dwords, service, queue, instance, nop, query;
        bool operator==(const ChannelLayout&) const = default;
    };
    ChannelLayout channelLayout{};
    const OSMetaClass* channelClasses[Channels]{};

    struct IPI
    {
        using Query = UInt32 (*)(void*, UInt32, UInt32, UInt32, UInt32*);
        using Build = UInt32 (*)(void*, UInt32, UInt32, const UInt32*, void*);
        using Submit = UInt32 (*)(void*, UInt32, UInt32, void*);
        Query query;
        Build build;
        Submit submit;

        bool resolve(void* service)
        {
            // Sonoma 的 HWLibs 缺少局部符号。逐槽核对 AmdTtlServices 的回调偏移和错误出口。
            const auto table = field<Address>(service, 0);
            if (table % sizeof(Address) || !hwLibs.contains(table, channelLayout.query + 3 * sizeof(Address))) {
                return false;
            }
            const auto* slots = reinterpret_cast<const Address*>(table + channelLayout.query);
            if (!hwLibs.method(slots[0]).find("\xFF\x93\xA8\x06\0\0\x85\xC0\x74\x1A\xFF\xC8\xB9\xBC\x02\0\xE0")
                || !hwLibs.method(slots[1]).find("\x48\x8B\x83\xB0\x06\0\0\x48\x85\xC0\x74\x71")
                || !hwLibs.method(slots[2]).find("\x49\x8B\x86\xB8\x06\0\0\x48\x85\xC0\x74\x30")) {
                return false;
            }
            query = reinterpret_cast<Query>(slots[0]);
            build = reinterpret_cast<Build>(slots[1]);
            submit = reinterpret_cast<Submit>(slots[2]);
            return true;
        }
    };

    struct Frame
    {
        UInt32 size, ib, fence, nopCommand, fenceCommand;
    };
    constexpr Frame DecodeFrame{0x100, 0x10, 0x48, 0, 2};
    constexpr Frame EncodeFrame{0x80, 0, 0x14, 0x12, 0x15};

    bool submitFence(const IPI& ipi, void* service, UInt32 queue, UInt32 instance, const Frame& spec,
                     const void* source, UInt32 nopDwords, UInt32 timestamp)
    {
        alignas(8) UInt8 frame[DecodeFrame.size];
        const auto ibDwords = (spec.fence - spec.ib) / sizeof(UInt32);
        if (!nopDwords || ibDwords % nopDwords) { return false; }
        memcpy(frame, source, spec.size);
        // 与 generateNOPs 一样按命令长度生成 NOP，保留原有的 Start、Trap 和 End。
        const auto build = [&](UInt32 command, UInt32 length, UInt32 value, UInt32 offset) {
            UInt32 info[3]{};
            if (ipi.query(service, queue, instance, command, info) != 0 || !info[0]) { return false; }
            alignas(8) const UInt32 args[8]{info[0], 0, length, 0, value};
            return ipi.build(service, queue, instance, args, frame + offset) == 0;
        };
        return build(spec.nopCommand, static_cast<UInt32>(ibDwords / nopDwords), 0, spec.ib)
            && build(spec.fenceCommand, 4, timestamp, spec.fence)
            && ipi.submit(service, queue, instance, frame) == 0;
    }

    template<bool Decode>
    UInt32 commit(void* channel, void* info)
    {
        const auto original = Decode ? decode : encode;
        auto* engine = __atomic_load_n(&replayEngine, __ATOMIC_ACQUIRE);
        if (!engine || !channel || !info || field<void*>(channel, channelLayout.owner) != engine) {
            return original(channel, info);
        }
        const auto flags = field<UInt32>(info, 0);
        const bool skip = (flags & SkipIB) || !field<UInt32>(info, channelLayout.length);
        const auto queue = field<UInt32>(channel, channelLayout.queue);
        const bool validQueue = Decode ? queue == 0 : queue == 1 || queue == 2;
        bool groupReplay = false;
        if (!skip && validQueue && (flags & Replay) && __atomic_load_n(&replayFlagsVerified, __ATOMIC_ACQUIRE)) {
            const auto deadline = __atomic_load_n(&groupReplayDeadline[queue], __ATOMIC_ACQUIRE);
            groupReplay = deadline && mach_absolute_time() <= deadline;
        }
        if (!skip && !groupReplay) { return original(channel, info); }

        const auto& spec = Decode ? DecodeFrame : EncodeFrame;
        const auto instance = field<UInt32>(channel, channelLayout.instance);
        const auto stamp = field<UInt32>(info, channelLayout.stamp);
        auto* service = field<void*>(channel, channelLayout.service);
        const auto* source = field<const void*>(channel, channelLayout.source);
        IPI ipi{};
        if (service && source && instance == 0 && validQueue
            && field<UInt32>(channel, channelLayout.dwords) == spec.size / sizeof(UInt32) && ipi.resolve(service)
            && submitFence(ipi, service, queue, instance, spec, source, field<UInt32>(channel, channelLayout.nop), stamp)) {
            count("NRedVCNFenceReplayCount", replays);
            if constexpr (Decode) { count("NRedVCNFenceReplayDec", decodeReplays); }
            else { count("NRedVCNFenceReplayEnc", encodeReplays); }
            if (groupReplay) { count("NRedVCNGroupReplaySkipped", groupReplays); }
            return stamp;
        }
        // 原生空请求返回 0。提交失败不能再走会跳过 fence 却返回原时间戳的分支。
        count("NRedVCNFenceReplayFail", replayFailures);
        return 0;
    }

    bool frameABI(RadeonImage::Window code, RadeonImage::Window init, RadeonImage::Window nop,
                  const Frame& spec, ChannelLayout& out)
    {
        auto* copy = code.find("\x49\x89\xFE\x8B\x5E");
        auto* skip = code.find("\x41\xF6\x45\0\x02\x0F\x85");
        auto* query = code.find("\x4C\x8D\x6D\xC8\x4D\x89\xE8\xFF\x90");
        auto* args = code.find("\x41\xC7\x44\x24\x08\x04\0\0\0\x41\x89\x5C\x24\x10");
        auto* done = code.find("\xEB\x02\x31\xDB\x89\xD8");
        if (!code.covers(copy, 30) || !code.covers(skip, 22) || !code.covers(query, 13)
            || !code.covers(args, 97) || !done || copy >= skip || query - skip < 29 || query >= args
            || !matches(copy + 6, "\x48\x8B\xB7") || !matches(copy + 13, "\x48\x8D\xBD")
            || copy[20] != 0xBA || field<UInt32>(copy, 21) != spec.size || copy[25] != 0xE8
            || !matches(skip + 11, "\x41\x83\x7D") || !matches(skip + 15, "\0\x0F\x84")
            || code.relative(skip + 7) != done + 4 || code.relative(skip + 18) != args + 54) { return false; }

        // 查询、构造和提交必须使用同一组对象字段，栈上的 fence 位置必须落在已复制的模板内。
        const auto* load = query - 29;
        const auto* build = args + 14;
        const auto* submit = build + 40;
        if (!matches(load, "\x49\x8B\xBE") || !matches(load + 7, "\x41\x8B\xB6")
            || !matches(load + 14, "\x41\x8B\x96") || !matches(load + 21, "\x48\x8B\x07\xB9")
            || field<UInt32>(load, 25) != spec.fenceCommand || memcmp(load, build, 21) || memcmp(load, submit, 21)
            || !matches(build + 21, "\x4C\x8D\x85") || !matches(build + 28, "\x48\x8B\x07\x4C\x89\xE1\xFF\x90")
            || !matches(submit + 21, "\x48\x8B\x07\x48\x8D\x8D") || !matches(submit + 31, "\xFF\x90")
            || done != submit + 37 || field<UInt32>(submit, 27) != field<UInt32>(copy, 16)
            || field<UInt32>(build, 24) != field<UInt32>(copy, 16) + spec.fence) { return false; }

        auto* size = init.find("\x48\x89\xFB\xC7\x87");
        auto* source = init.find("\x48\x89\x83");
        auto* fence = init.find("\x48\x8B\x03\x48\x89\xDF\xFF\x90\x58\x03\0\0");
        auto* divide = nop.find("\x41\xF7\xB7");
        auto* check = nop.find("\x83\xBF");
        auto* nopQuery = spec.nopCommand ? nop.find("\xB9\x12\0\0\0\xFF\x90") : nop.find("\x31\xC9\xFF\x90");
        auto* nopBuild = nop.find("\x4D\x89\xF0\xFF\x90");
        if (!init.covers(size, 13) || !init.covers(source, 7) || !fence || fence - init.data < 20
            || !matches(fence - 4, "\x49\x8D\x76") || fence[-1] != spec.fence
            || (spec.ib && (!matches(fence - 20, "\x49\x8D\x76") || fence[-17] != spec.ib))
            || field<UInt32>(size, 9) != spec.size / 4 || field<UInt32>(source, 3) != field<UInt32>(copy, 9)
            || !nop.covers(divide, 10) || !matches(divide + 7, "\x89\x41\x08")
            || !nop.covers(check, 7) || field<UInt32>(check, 2) != field<UInt32>(divide, 3)
            || !nop.covers(nopQuery, 11) || !nop.covers(nopBuild, 9) || nopQuery - nop.data < 24) { return false; }

        out.stamp = copy[5];
        out.length = skip[14];
        out.source = field<UInt32>(source, 3);
        out.dwords = field<UInt32>(size, 5);
        out.service = field<UInt32>(load, 3);
        out.queue = field<UInt32>(load, 10);
        out.instance = field<UInt32>(load, 17);
        out.nop = field<UInt32>(divide, 3);
        out.query = field<UInt32>(query, 9);
        return out.stamp >= 4 && out.stamp < out.length && out.length < 128 && !(out.stamp % 4 || out.length % 4)
            && out.dwords > out.owner && out.dwords % 4 == 0 && out.dwords < out.instance && out.instance % 4 == 0
            && out.instance < out.service && out.service % 8 == 0 && out.service + sizeof(Address) <= out.nop
            && out.nop % 4 == 0 && out.nop < out.queue && out.queue % 4 == 0 && out.queue < out.source
            && out.source % 8 == 0 && out.source <= 0xFFF8
            && field<UInt32>(nopQuery - 24, 3) == out.service && field<UInt32>(nopQuery - 24, 10) == out.queue
            && field<UInt32>(nopQuery - 24, 17) == out.instance
            && out.query && out.query <= 0x1000 && out.query % sizeof(Address) == 0
            && field<UInt32>(nopQuery, spec.nopCommand ? 7 : 4) == out.query
            && field<UInt32>(build, 36) == out.query + sizeof(Address)
            && field<UInt32>(nopBuild, 5) == out.query + sizeof(Address)
            && field<UInt32>(submit, 33) == out.query + 2 * sizeof(Address);
    }

    bool installReplay(const RadeonImage::Resolver& resolver)
    {
        constexpr char ChannelInit[] = "__ZN27AMDRadeonX6000_AMDHWChannel4initEiP30AMDRadeonX6000_IAMDHWInterface"
                                       "P27AMDRadeonX6000_IAMDHWEngineP25AMDRadeonX6000_IAMDHWRingPKc";
        constexpr char Dec[] = "__ZN32AMDRadeonX6000_AMDVCN2DecChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO";
        constexpr char Enc[] = "__ZN32AMDRadeonX6000_AMDVCN2EncChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO";
        const auto owner = resolver.method(ChannelInit);
        const auto dec = resolver.method(Dec);
        const auto enc = resolver.method(Enc);
        const auto decInit = resolver.method("__ZN32AMDRadeonX6000_AMDVCN2DecChannel36initializeIndirectCommandBufferFrameEv");
        const auto encInit = resolver.method("__ZN32AMDRadeonX6000_AMDVCN2EncChannel36initializeIndirectCommandBufferFrameEv");
        const auto decNop = resolver.method("__ZN32AMDRadeonX6000_AMDVCN2DecChannel12generateNOPsEjPv");
        const auto encNop = resolver.method("__ZN32AMDRadeonX6000_AMDVCN2EncChannel12generateNOPsEjPv");
        const auto decTable = resolver.table("__ZTV32AMDRadeonX6000_AMDVCN2DecChannel");
        const auto encTable = resolver.table("__ZTV32AMDRadeonX6000_AMDVCN2EncChannel");
        const auto llqTable = resolver.table("__ZTV35AMDRadeonX6000_AMDVCN2EncLLQChannel");
        const auto d = reinterpret_cast<Address>(dec.data), e = reinterpret_cast<Address>(enc.data);
        auto* decSlot = resolver.image.slot(decTable, d);
        auto* encSlot = resolver.image.slot(encTable, e);
        auto* llqSlot = resolver.image.slot(llqTable, e);
        if (!decSlot || !encSlot || !llqSlot || llqSlot == encSlot || d == e
            || reinterpret_cast<Address>(decSlot) - decTable != reinterpret_cast<Address>(encSlot) - encTable
            || reinterpret_cast<Address>(encSlot) - encTable != reinterpret_cast<Address>(llqSlot) - llqTable) {
            return false;
        }
        const Address classes[] = {
            resolver.symbol("__ZN32AMDRadeonX6000_AMDVCN2DecChannel10gMetaClassE"),
            resolver.symbol("__ZN32AMDRadeonX6000_AMDVCN2EncChannel10gMetaClassE"),
            resolver.symbol("__ZN35AMDRadeonX6000_AMDVCN2EncLLQChannel10gMetaClassE"),
        };
        for (auto address : classes) {
            if (address % alignof(OSMetaClass) || !resolver.image.contains(address, sizeof(OSMetaClass))) { return false; }
        }
        ChannelLayout checked{};
        return resolver.install([&] {
            auto* save = owner.find("\x4D\x89\xC4\x48\x89\x4D");
            constexpr UInt8 mask[] = {0xFF, 0xFF, 0xF7, 0xFF, 0xFF, 0xFF, 0xFF};
            auto* restore = owner.unique("\x4C\x89\x73\x20\x48\x8B\x45", sizeof(mask), mask);
            if (!owner.covers(save, 7) || !owner.covers(restore, 16) || save >= restore || save[6] != restore[7]
                || !matches(restore + 8, "\x48\x89\x43") || !matches(restore + 12, "\x4C\x89\x63")
                || restore[11] <= restore[3] || restore[11] % sizeof(Address) || restore[11] >= restore[15]) {
                return false;
            }
            ChannelLayout decodeLayout{}, encodeLayout{};
            decodeLayout.owner = encodeLayout.owner = restore[11];
            if (!frameABI(dec, decInit, decNop, DecodeFrame, decodeLayout)
                || !frameABI(enc, encInit, encNop, EncodeFrame, encodeLayout) || decodeLayout != encodeLayout
                || (checked.owner && checked != decodeLayout)) { return false; }
            checked = decodeLayout;
            return resolver.image.slot(decTable, d) == decSlot && resolver.image.slot(encTable, e) == encSlot
                && resolver.image.slot(llqTable, e) == llqSlot;
        }, [&] {
            channelLayout = checked;
            for (size_t i = 0; i < Channels; ++i) {
                channelClasses[i] = reinterpret_cast<const OSMetaClass*>(classes[i]);
            }
            decode = reinterpret_cast<Commit>(d);
            encode = reinterpret_cast<Commit>(e);
            *decSlot = reinterpret_cast<Address>(commit<true>);
            *encSlot = *llqSlot = reinterpret_cast<Address>(commit<false>);
        });
    }
}

void VCNRecovery::setHWLibs(RadeonImage image) { hwLibs = image; }

void VCNRecovery::prepareFaultAccess(const RadeonImage::Resolver& resolver)
{
    const auto table = resolver.table(VCNKernelData::Table5000);
    auto* getter = resolver.image.uniqueSlot(table, [&](Address address) {
        constexpr char code[] = "\x55\x48\x89\xE5\x48\x8B\x87\x88\x03\0\0\x5D\xC3";
        return resolver.image.contains(address, sizeof(code) - 1) && matches(reinterpret_cast<const UInt8*>(address), code);
    });
    const auto read = resolver.method("__ZN25AMDRadeonX5000_AMDGFX9VMM14getVMFaultInfoE16eAMD_VM_HUB_TYPEPN23AMDRadeonX5000_AMDHWVMM13VM_FAULT_INFOE");
    const auto clear = resolver.method("__ZN25AMDRadeonX5000_AMDGFX9VMM12clearVMFaultE16eAMD_VM_HUB_TYPE");
    if (!getter || !read.find("\x48\x8B\x55\xD0\x4C\x89\x22\x44\x89\x72\x14\x44\x89\xF1\xC1\xE9\x14\x83\xE1\x0F\x89\x4A\x08"
                                 "\x44\x89\xF1\xC1\xE9\x12\x80\xE1\x01\x88\x4A\x0C\x41\xC1\xEE\x09\x41\x81\xE6\xFF\x01\0\0\x44\x89\x72\x10")
        || !clear.find("\x89\xF0\xC6\x84\x07\x20\x12\0\0\x01")) { return; }
    getVMM = reinterpret_cast<decltype(getVMM)>(*getter);
    readFault = reinterpret_cast<decltype(readFault)>(read.data);
    clearFault = reinterpret_cast<decltype(clearFault)>(clear.data);
}

void VCNRecovery::prepareReplayFlags(const RadeonImage::Resolver& resolver)
{
    const auto method = resolver.method("__ZN30AMDRadeonX5000_AMDAccelChannel13replayBuffersEP11IOAccelTask");
    const auto* replay = method.find("\xFF\x90\x80\x01\0\0\x80\x8D\xB8\xFE\xFF\xFF\x20");
    const auto* skip = method.find("\x80\x8D\xB8\xFE\xFF\xFF\x02\xC7\x85\xBC\xFE\xFF\xFF\0\0\0\0");
    const auto* culprit = method.find("\x0F\xBA\x65\xD4\x08\x72\x06\x4C\x3B\x75\xB8\x75\x2C");
    const bool verified = replay && skip && culprit && replay < culprit && culprit < skip
        && skip - culprit + 17 == 13 + culprit[12] && method.covers(skip, 18);
    __atomic_store_n(&replayFlagsVerified, verified, __ATOMIC_RELEASE);
    NRed::singleton().setProp32("NRedVCNReplayFlagVerified", verified);
}

void VCNRecovery::install(const RadeonImage::Resolver& resolver, Address table)
{
    const auto major = currentKernelVersion().major();
    const bool known = table && major >= 23 && major <= 25;
    auto& red = NRed::singleton();
    UInt32 reset = 0, replay = 0;
    bool keepAlive = false;
    if (!checkKernelArgument("-NRedNoVCNResetFix")) {
        reset = known && installReset(resolver, table, keepAlive) ? 1 : Rejected;
    }
    if (!checkKernelArgument("-NRedNoVCNFenceReplay")) {
        replay = known && installReplay(resolver) ? 1 : Rejected;
    }
    red.setProp32("NRedVCNResetFix", reset);
    red.setProp32("NRedVCNDecKeepAlive", reset == 1 && keepAlive);
    red.setProp32("NRedVCNFenceReplayFix", replay);
}

void VCNRecovery::bind(void* engine, UInt32 size)
{
    const bool ready = stopRing && layout.stop.users[0] != 0
        && layout.stop.users[1] + sizeof(UInt32) <= size;
    if (ready) { __atomic_store_n(&groupEngine, engine, __ATOMIC_RELEASE); }
    bool replay = decode != nullptr;
    for (auto* meta : channelClasses) {
        if (!meta || channelLayout.source + sizeof(void*) > meta->getClassSize()) { replay = false; break; }
    }
    if (replay) { __atomic_store_n(&replayEngine, engine, __ATOMIC_RELEASE); }
    NRed::singleton().setProp32("NRedVCNFenceReplayReady", replay);
    NRed::singleton().setProp32("NRedVCNResetGroupReady", ready);
}

void VCNRecovery::unbind(void* engine)
{
    void* expected = engine;
    if (__atomic_compare_exchange_n(&replayEngine, &expected, nullptr, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
        clearGroupReplay();
        NRed::singleton().setProp32("NRedVCNFenceReplayReady", 0);
    }
    if (__atomic_compare_exchange_n(&groupEngine, &engine, nullptr, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
        __atomic_store_n(&decodeDeferred, false, __ATOMIC_RELEASE);
        __atomic_store_n(&suspending, false, __ATOMIC_RELEASE);
        NRed::singleton().setProp32("NRedVCNResetGroupReady", 0);
    }
}
