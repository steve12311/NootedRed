#pragma once

#include <RadeonImage.hpp>
#include <VCNQueueLayout.hpp>
#include <libkern/c++/OSMetaClass.h>

namespace VCNRecoveryABI
{
    using Address = mach_vm_address_t;
    using Reset = bool (*)(void*, UInt32, UInt32*);
    using Interrupt = bool (*)(void*);
    using Commit = UInt32 (*)(void*, void*);
    using QueueAction = bool (*)(void*, UInt32);
    using SuspendAction = void (*)(void*, bool);
    constexpr UInt32 Channels = 3;
    constexpr UInt32 Rejected = ~UInt32{0};
    constexpr UInt32 SkipIB = 0x02;
    constexpr UInt32 Replay = 0x20;
    struct EngineLayout
    {
        VCNQueueLayout::Layout stop;
        UInt32 hardware, rings, channels, queues;
        bool operator==(const EngineLayout&) const = default;
    };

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

    inline bool resetABI(RadeonImage::Window reset, RadeonImage::Window irq, RadeonImage::Window init,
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

    struct ChannelLayout
    {
        UInt32 owner, stamp, length, source, dwords, service, queue, instance, nop, query;
        bool operator==(const ChannelLayout&) const = default;
    };
    struct IPI
    {
        using Query = UInt32 (*)(void*, UInt32, UInt32, UInt32, UInt32*);
        using Build = UInt32 (*)(void*, UInt32, UInt32, const UInt32*, void*);
        using Submit = UInt32 (*)(void*, UInt32, UInt32, void*);
        Query query;
        Build build;
        Submit submit;

        bool resolve(void* service, RadeonImage hwLibs, UInt32 queryOffset, bool x6800 = false)
        {
            // Sonoma 的 HWLibs 缺少局部符号。逐槽核对 AmdTtlServices 的回调偏移和错误出口。
            const auto table = field<Address>(service, 0);
            if (table % sizeof(Address) || !hwLibs.contains(table, queryOffset + 3 * sizeof(Address))) {
                return false;
            }
            const auto* slots = reinterpret_cast<const Address*>(table + queryOffset);
            const auto* q = RadeonImage::match(hwLibs.method(slots[0]), "\xFF\x93?\x06\0\0\x85\xC0\x74\x1A\xFF\xC8\xB9\xBC\x02\0\xE0");
            const auto* b = RadeonImage::match(hwLibs.method(slots[1]), "\x48\x8B\x83?\x06\0\0\x48\x85\xC0\x74\x71");
            const auto* s = RadeonImage::match(hwLibs.method(slots[2]), "\x49\x8B\x86?\x06\0\0\x48\x85\xC0\x74\x30");
            if (!q || !b || !s || q[2] != (x6800 ? 0xA0 : 0xA8) || b[3] != q[2] + 8 || s[3] != b[3] + 8) {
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

    inline bool submitFence(const IPI& ipi, void* service, UInt32 queue, UInt32 instance, const Frame& spec,
                     const void* source, UInt32 nopDwords, UInt32 timestamp, bool checkSizes = false)
    {
        alignas(8) UInt8 frame[DecodeFrame.size];
        const auto ibDwords = (spec.fence - spec.ib) / sizeof(UInt32);
        if (!nopDwords || ibDwords % nopDwords) { return false; }
        memcpy(frame, source, spec.size);
        // 与 generateNOPs 一样按命令长度生成 NOP，保留原有的 Start、Trap 和 End。
        const auto build = [&](UInt32 command, UInt32 length, UInt32 value, UInt32 offset) {
            UInt32 info[3]{};
            if (ipi.query(service, queue, instance, command, info) != 0 || !info[0]) { return false; }
            const auto bytes = offset == spec.ib ? nopDwords * 4 : (spec.ib ? 32U : 16U);
            if (checkSizes && info[1] != bytes) { return false; }
            alignas(8) const UInt32 args[8]{info[0], 0, length, 0, value};
            return ipi.build(service, queue, instance, args, frame + offset) == 0;
        };
        return build(spec.nopCommand, static_cast<UInt32>(ibDwords / nopDwords), 0, spec.ib)
            && build(spec.fenceCommand, 4, timestamp, spec.fence)
            && ipi.submit(service, queue, instance, frame) == 0;
    }

    inline bool frameABI(RadeonImage::Window code, RadeonImage::Window init, RadeonImage::Window nop,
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

    struct ChannelHooks
    {
        ChannelLayout layout;
        Address tables[Channels];
        const OSMetaClass* classes[Channels];
        Commit decode, encode;
    };

    template<typename Verify, typename Apply>
    bool installChannels(const RadeonImage::Resolver& resolver, Verify verify, Apply apply)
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
        const Address tables[] = {decTable, encTable, llqTable};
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
            return verify(decodeLayout, restore[15], tables)
                && resolver.image.slot(decTable, d) == decSlot && resolver.image.slot(encTable, e) == encSlot
                && resolver.image.slot(llqTable, e) == llqSlot;
        }, [&] {
            ChannelHooks hooks{checked, {decTable, encTable, llqTable}, {},
                               reinterpret_cast<Commit>(d), reinterpret_cast<Commit>(e)};
            for (size_t i = 0; i < Channels; ++i) {
                hooks.classes[i] = reinterpret_cast<const OSMetaClass*>(classes[i]);
            }
            apply(hooks, *decSlot, *encSlot, *llqSlot);
        });
    }

    inline bool replayABI(RadeonImage::Window method)
    {
        const auto* replay = method.find("\xFF\x90\x80\x01\0\0\x80\x8D\xB8\xFE\xFF\xFF\x20");
        const auto* skip = method.find("\x80\x8D\xB8\xFE\xFF\xFF\x02\xC7\x85\xBC\xFE\xFF\xFF\0\0\0\0");
        const auto* culprit = method.find("\x0F\xBA\x65\xD4\x08\x72\x06\x4C\x3B\x75\xB8\x75\x2C");
        return replay && skip && culprit && replay < culprit && culprit < skip
            && skip - culprit + 17 == 13 + culprit[12] && method.covers(skip, 18);
    }
}    // namespace VCNRecoveryABI
