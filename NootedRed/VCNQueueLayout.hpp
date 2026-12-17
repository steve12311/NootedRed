#pragma once

#include <IOKit/IOTypes.h>
#include <libkern/libkern.h>

namespace VCNQueueLayout
{
    constexpr UInt32 DecodeChannel = 8;
    constexpr UInt32 EncodeChannel = 9;

    struct Layout
    {
        UInt32 users[2];
        UInt32 enabled;
        UInt32 releaseSlot;
        bool operator==(const Layout&) const = default;
    };

    inline UInt32 read32(const UInt8* data)
    {
        UInt32 value;
        memcpy(&value, data, sizeof(value));
        return value;
    }

    // 只读解析原生 stopQueue，核对三处释放调用后提取联合复位所需的引用计数和启用标志。
    inline bool readStop(const UInt8* code, size_t size, Layout& layout)
    {
        constexpr UInt8 entry[] = {0x55, 0x48, 0x89, 0xE5};
        constexpr UInt8 select[] = {0x41, 0x56, 0x53, 0x48, 0x89, 0xFB, 0x83, 0xFE, 8, 0x75};
        constexpr UInt8 dec[] = {0xFF, 0x8B};
        constexpr UInt8 release[] = {0x48, 0x8B, 3, 0x48, 0x89, 0xDF, 0xFF, 0x90};
        constexpr UInt8 encode[] = {0x41, 0x89, 0xF6, 0x41, 0x8D, 0x46, 0xF7, 0x83, 0xF8, 1, 0x77};
        if (size < sizeof(entry) || memcmp(code, entry, sizeof(entry))) { return false; }
        const UInt8* branch = nullptr;
        for (size_t i = sizeof(entry); i + sizeof(select) < size; ++i) {
            if (memcmp(code + i, select, sizeof(select))) { continue; }
            if (branch) { return false; }
            branch = code + i + sizeof(select);
        }
        if (!branch) { return false; }
        const auto* end = code + size;
        const auto* decode = branch + 1;
        if (end - decode < 44 || *branch != 44 || memcmp(decode, dec, sizeof(dec))
            || decode[6] != 0x0F || decode[7] != 0x85 || decode[12] != 0xBE
            || read32(decode + 13) != DecodeChannel) { return false; }

        const auto* enabled = decode + 17;
        const auto* call = enabled + 10;
        const auto* enc = decode + *branch;
        const auto idle = read32(decode + 8);
        const auto flag = enabled[2];
        if (flag < sizeof(void*) || flag >= 0x80
            || !((enabled[0] == 0xF6 && enabled[1] == 0x43 && enabled[3] == 1)
                 || (enabled[0] == 0x80 && enabled[1] == 0x7B && !enabled[3]))
            || enabled[4] != 0x0F || enabled[5] != 0x84 || memcmp(call, release, sizeof(release))
            || call[12] != 0xE9 || idle < 0x60 || idle >= static_cast<size_t>(end - (decode + 12))
            || read32(enabled + 6) != idle - 15 || read32(call + 13) != idle - 32
            || end - enc < 50 || memcmp(enc, encode, sizeof(encode))
            || memcmp(enc + 12, dec, sizeof(dec)) || enc[18] != 0x75) { return false; }

        const auto releaseSlot = read32(call + 8);
        const auto users = read32(decode + 2);
        if (!releaseSlot || releaseSlot > 0x1000 || releaseSlot % sizeof(void*)
            || users < 0x20 || users > 0xFFF8 || users % alignof(UInt32)
            || read32(enc + 14) != users + sizeof(UInt32) || users <= flag) { return false; }

        const bool shared = enc[11] == 0x26;
        const auto* guard = enc + 20;
        const auto* first = guard + (shared ? 6 : 7);
        if (memcmp(first, release, 6) || first[6] != 0xBE || read32(first + 7) != EncodeChannel
            || memcmp(first + 11, call + 6, 6)) { return false; }
        const auto* second = first + 17;
        if (shared) {
            // 第二个编码通道跳到共享的释放分支。
            const UInt8 check[] = {0x80, 0x7B, flag, 0, 0x74, 0x6C};
            const UInt8 target[] = {0x80, 0x7B, flag, 0, 0x74, 0x0C};
            if (enc[19] != 0x72 || memcmp(guard, check, sizeof(check))
                || second[0] != 0xBE || read32(second + 1) != EncodeChannel + 1 || second[5] != 0xEB
                || second[6] != 0x42 || end - second < 7 + second[6] + 18) { return false; }
            second += 7 + second[6];
            if (memcmp(second, target, sizeof(target)) || memcmp(second + sizeof(target), call, 12)) { return false; }
        }
        else {
            const UInt8 test[] = {0x8A, 0x43, flag, 0xA8, 1, 0x74, 0x14};
            const UInt8 compare[] = {0x8A, 0x43, flag, 0x3C, 1, 0x75, 0x14};
            const UInt8 lowLatency[] = {0x8A, 0x43, flag, 0xBE, 10, 0, 0, 0, 0xA8, 1, 0x74, 0x38};
            if (enc[11] != 0x3A || enc[19] != 0x5C || end - second < 24
                || (memcmp(guard, test, sizeof(test)) && memcmp(guard, compare, sizeof(compare)))
                || memcmp(second, lowLatency, sizeof(lowLatency)) || memcmp(second + sizeof(lowLatency), call, 12)) {
                return false;
            }
        }
        layout.users[0] = users;
        layout.users[1] = users + sizeof(UInt32);
        layout.enabled = flag;
        layout.releaseSlot = releaseSlot;
        return true;
    }

    struct DrainLayout
    {
        Layout stop;
        UInt32 accelerator, channels[3], submitted;
    };

    inline bool calls(const UInt8* instruction, const UInt8* target)
    {
        return instruction[0] == 0xE8
            && reinterpret_cast<uintptr_t>(instruction + 5)
                + static_cast<uintptr_t>(static_cast<SInt32>(read32(instruction + 1)))
                == reinterpret_cast<uintptr_t>(target);
    }

    // 用原生休眠路径核对硬件队列、加速通道和最后提交时间戳的布局。
    inline bool readSuspend(const UInt8* code, size_t size, const UInt8* wait, DrainLayout& layout)
    {
        constexpr UInt8 loadChannel[] = {0x48, 0x8B, 0xBB};
        constexpr UInt8 lookup[] = {0x48, 0x85, 0xFF, 0x74, 0x2E, 0x4C, 0x8B, 0x73};
        constexpr UInt8 getIndex[] = {0x48, 0x8B, 0x07, 0xFF, 0x90};
        constexpr UInt8 getChannel[] = {0x49, 0x8B, 0x0E, 0x4C, 0x89, 0xF7, 0x89, 0xC6, 0xFF, 0x91};
        constexpr UInt8 loadStamp[] = {0x48, 0x85, 0xC0, 0x74, 0x0E, 0x8B, 0xB0};
        constexpr UInt8 callWait[] = {0x48, 0x89, 0xC7, 0xE8};
        constexpr UInt8 release[] = {0x48, 0x8B, 0x03, 0x48, 0x89, 0xDF, 0xBE};
        constexpr UInt8 releaseCall[] = {0xFF, 0x90};
        size_t matches = 0;
        for (size_t i = 0; i + 75 <= size; ++i) {
            const auto* block = code + i;
            if (memcmp(block, loadChannel, sizeof(loadChannel))
                || memcmp(block + 7, lookup, sizeof(lookup))
                || memcmp(block + 16, getIndex, sizeof(getIndex))
                || memcmp(block + 25, getChannel, sizeof(getChannel))
                || memcmp(block + 39, loadStamp, sizeof(loadStamp))
                || memcmp(block + 50, callWait, sizeof(callWait))
                || memcmp(block + 58, release, sizeof(release))
                || memcmp(block + 69, releaseCall, sizeof(releaseCall)) || read32(block + 71) != layout.stop.releaseSlot) { continue; }
            const auto channel = read32(block + 65);
            if (channel < DecodeChannel || channel > EncodeChannel + 1 || !calls(block + 53, wait)) { continue; }
            const auto index = channel - DecodeChannel;
            const auto field = read32(block + 3);
            const auto getIndexSlot = read32(block + 21);
            const auto getChannelSlot = read32(block + 35);
            const auto stamp = read32(block + 46);
            if ((matches & (1U << index)) || !field || field > 0xFFF8 || field % sizeof(void*)
                || block[15] < sizeof(void*) || block[15] >= 0x80 || block[15] % sizeof(void*)
                || getIndexSlot != 0x120 || getChannelSlot != 0x1A0
                || !stamp || stamp > 0xFFFC || stamp % alignof(UInt32)
                || (matches && (layout.accelerator != block[15] || layout.submitted != stamp))) { return false; }
            layout.accelerator = block[15];
            layout.channels[index] = field;
            layout.submitted = stamp;
            matches |= 1U << index;
        }
        return matches == 7 && layout.channels[1] == layout.channels[0] + sizeof(void*)
            && layout.channels[2] == layout.channels[1] + sizeof(void*);
    }

    struct AccelChannels
    {
        UInt32 array, count, submitted;
        bool operator==(const AccelChannels&) const = default;

        static constexpr UInt32 Capacity = 128;
    };

    // 复位后的原生等待先核对通道索引，再从加速器的通道数组读最后提交时间戳。
    inline bool readAccelChannels(const UInt8* code, size_t size, const UInt8* wait, AccelChannels& out)
    {
        constexpr UInt8 LoadCount[] = {0x48, 0x8B, 0x43, 0x18, 0x8B, 0x88};
        constexpr UInt8 BoundedIndex[] = {0x49, 0x39, 0xCE, 0x73, 0x0A, 0x4A, 0x8B, 0xBC, 0xF0};
        constexpr UInt8 LoadSubmitted[] = {0xEB, 0x02, 0x31, 0xFF, 0x8B, 0xB7};
        constexpr UInt8 NextChannel[] = {0x49, 0xFF, 0xC6, 0x4D, 0x39, 0xF7};
        bool found = false;
        AccelChannels layout{};
        for (size_t i = 0; i + 44 <= size; ++i) {
            const auto* block = code + i;
            if (memcmp(block, LoadCount, sizeof(LoadCount))
                || memcmp(block + 10, BoundedIndex, sizeof(BoundedIndex))
                || memcmp(block + 23, LoadSubmitted, sizeof(LoadSubmitted))
                || !calls(block + 33, wait) || memcmp(block + 38, NextChannel, sizeof(NextChannel))) { continue; }
            if (found) { return false; }
            layout = {read32(block + 19), read32(block + 6), read32(block + 29)};
            if (layout.array < sizeof(void*) || layout.array % sizeof(void*) || layout.count > 0xFFFC
                || layout.count != layout.array + AccelChannels::Capacity * sizeof(void*)
                || layout.submitted < sizeof(void*) || layout.submitted > 0xFFFC
                || layout.submitted % alignof(UInt32)) { return false; }
            found = true;
        }
        if (found) { out = layout; }
        return found;
    }

    constexpr UInt32 ChannelIndexSlot = 0x120;
    constexpr UInt8 ChannelIndexGetter[] = {0x55, 0x48, 0x89, 0xE5, 0x8B, 0x47, 0x0C, 0x5D, 0xC3};
    constexpr UInt8 SuspendLookup[] = {0x48, 0x8B, 0x07, 0xFF, 0x90, 0x20, 0x01, 0, 0,
                                       0x49, 0x8B, 0x0E, 0x4C, 0x89, 0xF7, 0x89, 0xC6,
                                       0xFF, 0x91, 0xA0, 0x01, 0, 0};
    constexpr size_t SuspendLookups = 8;

    inline bool findSuspendLookups(const UInt8* code, size_t size, UInt32 accelerator,
                                   size_t (&offsets)[SuspendLookups])
    {
        constexpr UInt8 LoadAccelerator[] = {0x4C, 0x8B, 0x73};
        size_t found = 0;
        size_t checked[SuspendLookups]{};
        for (size_t i = 0; i + sizeof(SuspendLookup) <= size; ++i) {
            if (memcmp(code + i, SuspendLookup, sizeof(SuspendLookup))) { continue; }
            if (found == SuspendLookups || i < 4 || memcmp(code + i - 4, LoadAccelerator, sizeof(LoadAccelerator))
                || code[i - 1] != accelerator) { return false; }
            checked[found++] = i;
        }
        if (found != SuspendLookups) { return false; }
        memcpy(offsets, checked, sizeof(checked));
        return true;
    }

    inline void replaceSuspendLookup(UInt8* site, uintptr_t lookup)
    {
        // rdi 指向硬件通道，r14 指向加速器。保留 rax 返回值和调用后的原生判空。
        constexpr UInt8 Call[] = {0x4C, 0x89, 0xF6, 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xD0};
        static_assert(sizeof(uintptr_t) == 8 && sizeof(Call) <= sizeof(SuspendLookup));
        memcpy(site, Call, sizeof(Call));
        memcpy(site + 5, &lookup, sizeof(lookup));
        memset(site + sizeof(Call), 0x90, sizeof(SuspendLookup) - sizeof(Call));
    }
}
