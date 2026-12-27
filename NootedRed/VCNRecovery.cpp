#include <Headers/kern_util.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <VCNKernelData.hpp>
#include <VCNRecoveryABI.hpp>
#include <VCNRecovery.hpp>
#include <kern/clock.h>
#include <libkern/c++/OSMetaClass.h>
#include <mach/mach_time.h>

namespace
{
    using namespace VCNRecoveryABI;
    constexpr UInt32 MMHubID = 1;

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

    ChannelLayout channelLayout{};
    const OSMetaClass* channelClasses[Channels]{};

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
            && field<UInt32>(channel, channelLayout.dwords) == spec.size / sizeof(UInt32) && ipi.resolve(service, hwLibs, channelLayout.query)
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

    bool installReplay(const RadeonImage::Resolver& resolver)
    {
        return installChannels(resolver, [](const ChannelLayout&, UInt8, const auto&) { return true; },
            [](const ChannelHooks& hooks, Address& dec, Address& enc, Address& llq) {
                channelLayout = hooks.layout;
                memcpy(channelClasses, hooks.classes, sizeof(channelClasses));
                decode = hooks.decode;
                encode = hooks.encode;
                dec = reinterpret_cast<Address>(commit<true>);
                enc = llq = reinterpret_cast<Address>(commit<false>);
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
    const bool verified = replayABI(method);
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
