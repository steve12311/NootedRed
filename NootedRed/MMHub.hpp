#pragma once
#include <RadeonImage.hpp>

namespace MMHub
{
    // X6000 可能先于 X5000 加载。只有确认回读未启用时才允许安装旧的停队列补丁。
    enum class Readback : UInt32 { Pending = 1, Off = 0, Installed = 3, Rejected = ~UInt32{0} };
    inline Readback state{Readback::Pending};

    inline bool needsStopFallback() { return state == Readback::Off || state == Readback::Rejected; }

    constexpr char Invalidate[] = "__ZN25AMDRadeonX5000_AMDGFX9VMM22programAndInvalidateVMEPK22AMD_VM_INVALIDATE_INFO";
    constexpr char Initialize[] = "__ZN33AMDRadeonX5000_AMDGFX9SDMAChannel27initializeVMInvalidateFrameEv";

    // 核对最后一次寄存器写入、按 hub 跳过的 REQ 回读以及紧随的 ACK 轮询。
    constexpr UInt8 WriteRequest[] = {
        0x49, 0x8B, 0x07, 0x4C, 0x89, 0xFF, 0xFF, 0x90, 0x20, 1, 0, 0, 0x49, 0xFF, 0xC6,
        0x49, 0x83, 0xFE, 9, 0x75, 0xD7, 0x48, 0x8B, 0x45, 0xD0, 0x83, 0x38, 0
    };
    constexpr UInt8 ReadRequest[] = {
        0x75, 0x0F,
        0x8B, 0x75, 0xB8, 0x49, 0x8B, 7, 0x4C, 0x89, 0xFF, 0xFF, 0x90, 0x18, 1, 0, 0,
        0x41, 0xBE, 0x32, 0, 0, 0, 0x8B, 0x75, 0xC0, 0x49, 0x8B, 7, 0x4C, 0x89, 0xFF,
        0xFF, 0x90, 0x18, 1, 0, 0
    };

    // 两版 POLL_REGMEM 构造块均无相对寻址。EAX 是本轮 REQ，R14 区分两个 hub。
    constexpr UInt8 Poll23[] = {
        0x81, 0xE1, 0, 0xFF, 0xFF, 0x8F, 0x83, 0xC9, 8, 0x41, 0x89, 0x8F, 0xC0, 0, 0, 0,
        0xC1, 0xE0, 2, 0x41, 0x89, 0x87, 0xC4, 0, 0, 0, 0x49, 0xC7, 0x87, 0xCC, 0, 0, 0, 0, 0, 0, 0,
        0x41, 0x8B, 0x87, 0xD4, 0, 0, 0, 0x21, 0xD0, 0x0D, 4, 0, 0xFF, 0x0F, 0x41, 0x89, 0x87, 0xD4, 0, 0, 0
    };
    constexpr UInt8 Poll24[] = {
        0x81, 0xE1, 0, 0xFF, 0xFF, 0x8F, 0x83, 0xC9, 8, 0x89, 0x8B, 0xC0, 0, 0, 0,
        0xC1, 0xE0, 2, 0x89, 0x83, 0xC4, 0, 0, 0, 0x48, 0xC7, 0x83, 0xCC, 0, 0, 0, 0, 0, 0, 0,
        0x8B, 0x83, 0xD4, 0, 0, 0, 0x21, 0xD0, 0x0D, 4, 0, 0xFF, 0x0F, 0x89, 0x83, 0xD4, 0, 0, 0
    };

    struct Plan
    {
        UInt8 *skip, *test, *poll, *end, *target;
        bool loop;

        bool operator==(const Plan&) const = default;

        void apply() const
        {
            // 把原生回读移到 hub 分支之前。保留 GFXHUB 附加操作和 MMHUB 原有的循环步进或返回路径。
            const size_t testSize = loop ? 3 : 4;
            auto* branch = end - 6 - testSize;
            UInt8 saved[4];
            memcpy(saved, test, testSize);
            const auto length = static_cast<size_t>(end - poll);
            memmove(test, poll, length);
            memset(test + length, 0x90, static_cast<size_t>(branch - (test + length)));
            memcpy(branch, saved, testSize);
            branch[testSize] = 0x0F;
            branch[testSize + 1] = loop ? 0x85 : 0x84;
            const auto displacement = static_cast<SInt32>(target - end);
            memcpy(end - sizeof(displacement), &displacement, sizeof(displacement));
            memset(skip, 0x90, 2);
        }
    };

    inline bool locate(RadeonImage::Window mmio, RadeonImage::Window sdma, Plan& plan)
    {
        auto* write = mmio.find(WriteRequest);
        auto* skip = mmio.find(ReadRequest);
        if (!write || !skip || write + sizeof(WriteRequest) != skip) { return false; }

        auto* request = sdma.find("\x8B\x45\xB0\x89\xC1\x44\x21\xC1");
        auto* ack = sdma.find("\x8B\x4D\xB8\xC1\xE1\x02");
        auto* loop = sdma.find("\x41\x8B\x8F\xC0\0\0\0\x4D\x85\xF6\x74\x18\x81\xE1\0\xFF\0\xC0"
                               "\x81\xC9\0\0\x05\0\x41\x89\x8F\xC0\0\0\0\xE9");
        auto* tail = sdma.find("\x8B\x8B\xC0\0\0\0\x41\xF6\xC6\x01\x0F\x84");
        auto* exit = sdma.find("\x48\x81\xC4\x98\0\0\0\x5B\x41\x5C\x41\x5D\x41\x5E\x41\x5F\x5D\xC3");
        if (!request || !ack || request >= ack || !exit || (loop != nullptr) == (tail != nullptr)) { return false; }

        auto* select = loop ? loop : tail;
        auto* poll = loop ? sdma.find(Poll23) : sdma.find(Poll24);
        auto* step = loop ? sdma.find("\x49\xFF\xC6\x49\x81\xC4\0\x02\0\0\x49\x83\xFE\x02\x0F\x85")
                          : sdma.find("\xBB\x01\0\0\0\x45\x31\xF6\xE9");
        auto* head = sdma.find("\x4C\x89\x6D\xB8\x4C\x89\x6D\xB0\x4C\x89\x6D\xA8");
        if (!head || !step || !poll || head >= request || ack >= select || poll - select != (loop ? 36 : 16)
            || exit - step < 13 || sdma.relative(poll - 4) != (loop ? step : step + 13)
            || sdma.relative(step + (loop ? 16 : 9)) != head) { return false; }

        constexpr UInt8 bypass[] = {0x81, 0xE1, 0, 0xFF, 0, 0xC0, 0x81, 0xC9, 0, 0, 5, 0, 0x89, 0x8B, 0xC0, 0, 0, 0};
        if (loop) {
            if (exit - step != 20) { return false; }
        }
        else if (exit - step != 13 + static_cast<int>(sizeof(bypass)) || memcmp(step + 13, bypass, sizeof(bypass))) {
            return false;
        }
        auto* end = poll + (loop ? sizeof(Poll23) : sizeof(Poll24));
        auto* test = select + (loop ? 7 : 6);
        if (end >= step || poll - test < (loop ? 9 : 10)) { return false; }
        plan = {skip, test, poll, end, loop ? step : exit, loop != nullptr};
        return true;
    }

    inline bool install(const RadeonImage::Resolver& resolver, UInt32 major)
    {
        if (major < 23 || major > 25) { return false; }
        const auto mmio = resolver.method(Invalidate);
        const auto sdma = resolver.method(Initialize, 0x800);
        Plan plan{};
        return resolver.install([&] {
            Plan next{};
            if (!locate(mmio, sdma, next) || (plan.skip && plan != next)) { return false; }
            plan = next;
            return true;
        }, [&] { plan.apply(); });
    }

    inline UInt32 configure(const RadeonImage::Resolver& resolver, UInt32 major, bool requested)
    {
        state = !requested ? Readback::Off : install(resolver, major) ? Readback::Installed : Readback::Rejected;
        return static_cast<UInt32>(state);
    }
}
