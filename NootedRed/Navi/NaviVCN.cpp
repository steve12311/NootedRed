#include <Headers/kern_util.hpp>
#include <Navi/NaviVCN.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <VCNRecoveryABI.hpp>
#include <kern/clock.h>
#include <mach/mach_time.h>

namespace Navi::VCN3
{
    namespace
    {
        using namespace VCNRecoveryABI;
        using Free = void (*)(void*);

        struct Session
        {
            bool resetting{};
            void* engine{};
            void* channels[Channels]{};
            UInt64 deadline{};

            void clear() { __atomic_store_n(&deadline, 0, __ATOMIC_RELEASE); }

            bool matches(void* owner, UInt32 q, void* channel) const
            {
                const auto until = __atomic_load_n(&deadline, __ATOMIC_ACQUIRE);
                return until && mach_absolute_time() <= until && __atomic_load_n(&engine, __ATOMIC_RELAXED) == owner
                    && __atomic_load_n(&channels[q], __ATOMIC_RELAXED) == channel
                    && until == __atomic_load_n(&deadline, __ATOMIC_ACQUIRE);
            }
        };

        struct Card
        {
            GPUContext* gpu{};
            RadeonImage libs{};
            Address table{};
            const OSMetaClass* meta{};
            UInt32 offsets[2]{};
            Session sessions[2]{};
            UInt32 groups{}, failures{}, fences{}, fenceFailures{};

            void report(const char* key, UInt32 value) const { gpu->provider()->setProperty(key, value, 32); }
            void count(const char* key, UInt32& counter) const
            {
                report(key, __atomic_add_fetch(&counter, 1U, __ATOMIC_RELAXED));
            }
        };

        Card cards[2]{};
        ChannelHooks hooks{};
        EngineLayout layout{};
        Address engineTable{};
        const OSMetaClass* engineMeta{};
        Reset stopRing{};
        QueueAction restart{};
        Interrupt enableInterrupt{};
        SuspendAction suspendResume{};
        Free freeEngine{};
        bool groupReplay{};

        // 共享通道类也用于 VCN2。先确认引擎类型，再读取 VCN3 私有字段。
        Card* identify(void* engine, UInt32& instance)
        {
            if (!engine || field<Address>(engine, 0) != engineTable || engineMeta->getClassSize() < 0x2D1
                || field<UInt8>(engine, 0x2D0) || field<UInt32>(engine, 0x48) != Channels) { return nullptr; }
            instance = field<UInt32>(engine, 0x25C);
            if (instance > 1 || field<UInt32>(engine, 0xC) != 8 + instance) { return nullptr; }
            const auto* hardware = field<void*>(engine, layout.hardware);
            if (!hardware) { return nullptr; }
            for (auto& card : cards) {
                const auto offset = card.offsets[instance];
                if (card.gpu && offset && field<Address>(hardware, 0) == card.table
                    && card.meta->getClassSize() >= offset + sizeof(void*)
                    && field<void*>(hardware, 0x10) == card.gpu->provider()
                    && field<void*>(hardware, offset) == engine) { return &card; }
            }
            return nullptr;
        }

        void* channelAt(void* engine, UInt32 q)
        {
            return field<void*>(engine, layout.channels + q * sizeof(Address));
        }

        bool validChannel(void* engine, UInt32 instance, UInt32 q, void* ch)
        {
            const auto& c = hooks.layout;
            const auto* ring = field<void*>(engine, layout.rings + q * sizeof(Address));
            return ch && ring && field<Address>(ch, 0) == hooks.tables[q]
                && hooks.classes[q]->getClassSize() >= c.source + sizeof(void*)
                && field<void*>(ch, c.owner) == engine && field<void*>(ch, c.owner + sizeof(void*)) == ring
                && field<UInt32>(ch, 0xC) < 32 && field<UInt32>(ch, c.queue) == q
                && field<UInt32>(ch, c.instance) == instance && field<void*>(ch, c.service) == field<void*>(engine, 0x250)
                && field<void*>(engine, 0x230 + q * sizeof(Address)) == ch && channelAt(engine, q) == ch
                && field<UInt64>(engine, layout.queues + q * sizeof(Address)) == ((UInt64{instance} << 32) | q);
        }

        UInt32 active(void* engine, UInt32 instance)
        {
            if (field<UInt8>(engine, layout.stop.enabled) != 1) { return 0; }
            const auto users = layout.stop.users[0];
            if (field<UInt64>(engine, users + (1 - instance) * 8) || field<UInt64>(engine, users + 16)) { return 0; }
            return (field<UInt32>(engine, users + instance * 8) ? 1U : 0U)
                | (field<UInt32>(engine, users + instance * 8 + 4) ? 6U : 0U);
        }

        bool resolveIPI(const Card& card, void* engine, IPI& ipi)
        {
            auto* service = field<void*>(engine, 0x250);
            return service && ipi.resolve(service, card.libs, hooks.layout.query, &card == &cards[0]);
        }

        bool recover(void* engine, UInt32 instance, UInt32 primary, UInt32 queues, const UInt32* bits, UInt32& mask)
        {
            UInt32 stopped = 0, combined = 0;
            bool ok = true;
            for (UInt32 i = 0; i < Channels; ++i) {
                const auto q = (primary + i) % Channels;
                if (!(queues & (1U << q))) { continue; }
                UInt32 affected = 0;
                const bool result = stopRing(engine, q, &affected);
                // 最后一步失败时驱动可能已经停环并写入掩码。
                if (affected) { stopped |= 1U << q; }
                if (!result || affected != bits[q] || active(engine, instance) != queues) {
                    ok = false;
                    break;
                }
                combined |= affected;
            }
            bool restarted = false;
            for (UInt32 q = 0; q < Channels; ++q) {
                if (!(stopped & (1U << q) & active(engine, instance))) { continue; }
                if (restart(engine, VCNQueueLayout::DecodeChannel + instance * 4 + q)) { restarted = true; }
                else { ok = false; }
            }
            if (restarted && !enableInterrupt(engine)) { ok = false; }
            if (!ok || !restarted || queues != stopped || active(engine, instance) != queues) { return false; }
            mask = combined;
            return true;
        }

        template<auto Resolve = resolveIPI>
        bool reset(void* engine, UInt32 ring, UInt32* mask)
        {
            if (!engine || !mask) { return false; }
            UInt32 instance{};
            auto* card = identify(engine, instance);
            if (!card) { return stopRing(engine, ring, mask); }
            auto& state = card->sessions[instance];
            *mask = 0;
            if (__atomic_exchange_n(&state.resetting, true, __ATOMIC_ACQUIRE)) { return false; }
            state.clear();
            const auto queues = active(engine, instance);
            IPI ipi{};
            bool ready = ring < Channels && (queues & (1U << ring)) && Resolve(*card, engine, ipi);
            UInt32 bits[Channels]{}, seen = 0;
            void* channels[Channels]{};
            for (UInt32 q = 0; ready && q < Channels; ++q) {
                if (!(queues & (1U << q))) { continue; }
                channels[q] = channelAt(engine, q);
                if (!validChannel(engine, instance, q, channels[q])) { ready = false; break; }
                bits[q] = 1U << field<UInt32>(channels[q], 0xC);
                ready = !(seen & bits[q]);
                seen |= bits[q];
            }
            const bool ok = ready ? recover(engine, instance, ring, queues, bits, *mask) : stopRing(engine, ring, mask);
            if (ready && ok && groupReplay && (queues & (queues - 1))) {
                UInt64 until;
                clock_interval_to_deadline(5, 1000000000U, &until);
                __atomic_store_n(&state.engine, engine, __ATOMIC_RELAXED);
                for (UInt32 q = 0; q < Channels; ++q) {
                    __atomic_store_n(&state.channels[q], channels[q], __ATOMIC_RELAXED);
                }
                __atomic_store_n(&state.deadline, until, __ATOMIC_RELEASE);
            }
            __atomic_store_n(&state.resetting, false, __ATOMIC_RELEASE);
            if (ready && !ok) { card->count("NRedVCNResetFailed", card->failures); }
            if (ready && ok && (queues & (queues - 1))) { card->count("NRedVCNResetGroupCount", card->groups); }
            return ok;
        }

        void invalidate(void* engine)
        {
            for (auto& card : cards) {
                for (auto& state : card.sessions) {
                    if (__atomic_load_n(&state.engine, __ATOMIC_ACQUIRE) == engine) { state.clear(); }
                }
            }
        }

        void suspend(void* engine, bool resume)
        {
            invalidate(engine);
            suspendResume(engine, resume);
        }

        void release(void* engine)
        {
            invalidate(engine);
            freeEngine(engine);
        }

        template<UInt32 Q, auto Resolve = resolveIPI>
        UInt32 commit(void* ch, void* info)
        {
            const auto original = Q ? hooks.encode : hooks.decode;
            const auto& c = hooks.layout;
            if (!ch || !info) { return original(ch, info); }
            const auto flags = field<UInt32>(info, 0);
            const bool skip = (flags & SkipIB) || !field<UInt32>(info, c.length);
            if (!skip && !(flags & Replay)) { return original(ch, info); }
            if (hooks.classes[Q]->getClassSize() < c.source + sizeof(void*)) { return original(ch, info); }
            auto* engine = field<void*>(ch, c.owner);
            UInt32 instance{};
            auto* card = identify(engine, instance);
            IPI ipi{};
            if (!card || (!skip && !card->sessions[instance].matches(engine, Q, ch))
                || !validChannel(engine, instance, Q, ch) || !Resolve(*card, engine, ipi)) { return original(ch, info); }

            const auto& spec = Q ? EncodeFrame : DecodeFrame;
            const auto stamp = field<UInt32>(info, c.stamp);
            const auto* source = field<void*>(ch, c.source);
            if (source && field<UInt32>(ch, c.dwords) == spec.size / 4
                && submitFence(ipi, field<void*>(ch, c.service), Q, instance, spec, source,
                               field<UInt32>(ch, c.nop), stamp, true)) {
                card->count("NRedVCNFenceReplayCount", card->fences);
                return stamp;
            }
            card->count("NRedVCNFenceReplayFail", card->fenceFailures);
            return 0;
        }

        const OSMetaClass* meta(const RadeonImage::Resolver& r, const char* name)
        {
            const auto addr = r.symbol(name);
            return !(addr % alignof(OSMetaClass)) && r.image.contains(addr, sizeof(OSMetaClass))
                ? reinterpret_cast<const OSMetaClass*>(addr) : nullptr;
        }

        struct Hardware
        {
            GPUContext* gpu;
            Address table;
            const OSMetaClass* type;
            RadeonImage::Window allocate;
            UInt32 offsets[2]{};

            // 从 VCN3 构造函数之后的成员写入定位各实例，不假定两张卡有相同的引擎数。
            bool verify(Address ctor, UInt32 expected)
            {
                if (!gpu) { return true; }
                if (!table || table % sizeof(Address) || !type || !ctor) { return false; }
                UInt32 found = 0;
                for (size_t i = 16; i + 12 <= allocate.size; ++i) {
                    const auto* call = allocate.data + i;
                    if (!VCNQueueLayout::calls(call, reinterpret_cast<const UInt8*>(ctor))) { continue; }
                    if (found >= expected || !matches(call - 16, "\xBF\xD8\x02\0\0\xE8")
                        || !matches(call - 6, "\x49\x89\xC6\x48\x89\xC7") || !matches(call + 5, "\x4C\x89\xB3")) {
                        return false;
                    }
                    const auto offset = field<UInt32>(call, 8);
                    if (offset < 0x18 || offset > 0xFFF8 || offset % sizeof(Address)
                        || (found && offset != offsets[0] + sizeof(Address))
                        || (offsets[found] && offsets[found] != offset)) { return false; }
                    offsets[found++] = offset;
                }
                return found == expected;
            }

            void bind(Card& card) const
            {
                card.gpu = gpu;
                card.table = table;
                card.meta = type;
                memcpy(card.offsets, offsets, sizeof(offsets));
            }
        };

        bool splitABI(RadeonImage::Window allocate)
        {
            // 三个系统分别用 cmp 0、cmp 1 和 test 1 判断统一队列标志。
            const auto* branch = RadeonImage::match(allocate, "??\xD0\x02\0\0???\xBF\x60\x01\0\0");
            if (!branch || !(matches(branch, "\x80\xBF\xD0\x02\0\0\0\x74")
                || matches(branch, "\x80\xBF\xD0\x02\0\0\x01\x75")
                || matches(branch, "\xF6\x87\xD0\x02\0\0\x01\x74"))) { return false; }
            if (!allocate.covers(branch, 9U + branch[8] + 5U)) { return false; }
            return matches(branch + 9 + branch[8], "\xBF\x60\x01\0\0");
        }

        bool patch(const Targets& targets, const RadeonImage::Resolver& r, bool resetFix, bool replayFix)
        {
            Hardware n21{targets.x6800, r.table("__ZTV32AMDRadeonX6000_AMDNavi21Hardware"),
                         meta(r, "__ZN32AMDRadeonX6000_AMDNavi21Hardware10gMetaClassE"),
                         r.method("__ZN32AMDRadeonX6000_AMDNavi21Hardware17allocateHWEnginesEv")};
            Hardware n23{targets.x6810, r.table("__ZTV32AMDRadeonX6000_AMDNavi23Hardware"),
                         meta(r, "__ZN32AMDRadeonX6000_AMDNavi23Hardware10gMetaClassE"),
                         r.method("__ZN32AMDRadeonX6000_AMDNavi23Hardware17allocateHWEnginesEv")};
            const auto ctor = r.symbol("__ZN30AMDRadeonX6000_AMDVCN3HWEngineC1Ev");
            const auto table = r.table("__ZTV30AMDRadeonX6000_AMDVCN3HWEngine");
            const auto* type = meta(r, "__ZN30AMDRadeonX6000_AMDVCN3HWEngine10gMetaClassE");
            const auto pci = r.method("__ZN26AMDRadeonX6000_AMDHardware4initEP11IOPCIDeviceP28AMDRadeonX6000_IAMDHWHandlerRjP16_GART_PARAMETERSP14_FB_PARAMETERS");
            const auto allocate = r.method("__ZN30AMDRadeonX6000_AMDVCN3HWEngine18allocateHWChannelsEv");
            const auto stop = r.method("__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel");
            const auto native = r.method("__ZN26AMDRadeonX6000_AMDHWEngine5resetE18_eAMD_HW_RING_TYPEPj");
            const auto irq = r.method("__ZN29AMDRadeonX6000_AMDVCNHWEngine24enableTimestampInterruptEv");
            const auto init = r.symbol("__ZN30AMDRadeonX6000_AMDVCN3HWEngine12initHardwareE21eAMDAccelVideoChannel");
            const auto power = r.symbol("__ZN29AMDRadeonX6000_AMDVCNHWEngine21setSuspendResumeStateEb");
            const auto destroy = r.symbol("__ZN30AMDRadeonX6000_AMDVCN3HWEngine4freeEv");
            const auto replay = r.method("__ZN30AMDRadeonX6000_AMDAccelChannel13replayBuffersEP11IOAccelTask");
            constexpr char Guard[] = "\x89\xF0\x83\xE6\xFB\x83\xC6\xF8\x83\xFE\x03\x72\x0D\x83\xE0\xFE\xBE\x0C\0\0\0\x83\xF8\x12\x75\x27";
            if (!table || !type || !r.image.contains(init, sizeof(Guard))) { return false; }
            const auto action = r.image.method(init + sizeof(Guard) - 1);
            const auto original = reinterpret_cast<Address>(native.data);
            auto* resetSlot = r.image.slot(table, original);
            auto* powerSlot = r.image.slot(table, power);
            auto* freeSlot = r.image.slot(table, destroy);
            EngineLayout checked{};
            const auto verify = [&](const ChannelLayout& c, UInt8 ring, const auto& tables) {
                if (c.owner != 0x28 || ring != 0x30) { return false; }
                for (auto channel : tables) {
                    constexpr auto offset = VCNQueueLayout::ChannelIndexSlot;
                    if (!r.image.contains(channel, offset + sizeof(Address))) { return false; }
                    const auto getter = field<Address>(reinterpret_cast<const void*>(channel), offset);
                    constexpr auto length = sizeof(VCNQueueLayout::ChannelIndexGetter);
                    if (!r.image.contains(getter, length)
                        || memcmp(reinterpret_cast<const void*>(getter), VCNQueueLayout::ChannelIndexGetter, length)) {
                        return false;
                    }
                }
                EngineLayout next{};
                if (!n21.verify(ctor, 2) || !n23.verify(ctor, 1)
                    || !RadeonImage::match(pci, "\x4D\x89\x6E\x10\x4D\x85\xED\x0F\x84????\xBE\x08\0\0\0\x4C\x89\xEF\xE8")
                    || !splitABI(allocate)
                    || !matches(reinterpret_cast<const UInt8*>(init), Guard)
                    || !action.find("\x48\x8B\x87\x50\x02\0\0\x8B\x97\x5C\x02\0\0\x4C\x8B\0\x48\x89\xC7\x31\xC9")
                    || !resetABI(native, irq, action, stop, next) || (checked.hardware && checked != next)
                    || next.hardware != 0x18 || next.stop.users[0] != 0x2B8 || next.queues != 0x1A0
                    || !irq.find("\x48\x8B\xBF\x30\x02\0\0")
                    || !stop.find("\x0B\x83\xC0\x02\0\0\x0B\x83\xC4\x02\0\0\x0B\x83\xC8\x02\0\0\x0B\x83\xCC\x02\0\0")
                    || !RadeonImage::match(stop, "\x41\x83\xFE\x0C\x75?\xFF\x8B\xC0\x02\0\0")
                    || !RadeonImage::match(stop, "\x41\x8D\x46\xF3\x83\xF8\x01\x77?\xFF\x8B\xC4\x02\0\0")
                    || !resetSlot || r.image.slot(table, original) != resetSlot
                    || !r.image.slot(table, init) || !r.image.slot(table, reinterpret_cast<Address>(irq.data))
                    || !powerSlot || !freeSlot || r.image.slot(table, power) != powerSlot
                    || r.image.slot(table, destroy) != freeSlot) { return false; }
                checked = next;
                return true;
            };
            return installChannels(r, verify, [&](const ChannelHooks& channels, Address& dec, Address& enc, Address& llq) {
                n21.bind(cards[0]);
                n23.bind(cards[1]);
                engineTable = table;
                engineMeta = type;
                layout = checked;
                hooks = channels;
                groupReplay = resetFix && replayFix && replayABI(replay);
                if (resetFix) {
                    stopRing = reinterpret_cast<Reset>(original);
                    restart = reinterpret_cast<QueueAction>(init);
                    enableInterrupt = reinterpret_cast<Interrupt>(irq.data);
                    suspendResume = reinterpret_cast<SuspendAction>(power);
                    freeEngine = reinterpret_cast<Free>(destroy);
                    *powerSlot = reinterpret_cast<Address>(suspend);
                    *freeSlot = reinterpret_cast<Address>(release);
                    *resetSlot = reinterpret_cast<Address>(reset<>);
                }
                if (replayFix) {
                    dec = reinterpret_cast<Address>(commit<0>);
                    enc = reinterpret_cast<Address>(commit<1>);
                    llq = reinterpret_cast<Address>(commit<2>);
                }
            });
        }
    }

    void setHWLibs(bool x6800, RadeonImage image) { cards[x6800 ? 0 : 1].libs = image; }

    void install(const Targets& targets, const RadeonImage::Resolver& resolver)
    {
        const auto major = currentKernelVersion().major();
        if (!targets || major < 23 || major > 25) { return; }
        const bool resetFix = !checkKernelArgument("-NRedNoVCNResetFix");
        const bool replayFix = !checkKernelArgument("-NRedNoVCNFenceReplay");
        const bool ok = (resetFix || replayFix) && patch(targets, resolver, resetFix, replayFix);
        GPUContext* devices[] = {targets.x6800, targets.x6810};
        for (auto* gpu : devices) {
            if (!gpu) { continue; }
            const auto status = ok ? 1U : Rejected;
            gpu->provider()->setProperty("NRedVCNResetFix", resetFix ? status : 0, 32);
            gpu->provider()->setProperty("NRedVCNFenceReplayFix", replayFix ? status : 0, 32);
            gpu->provider()->setProperty("NRedVCNReplayFlagVerified", ok && groupReplay, 32);
        }
    }
}    // namespace Navi::VCN3
