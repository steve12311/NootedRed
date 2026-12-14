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
        return true;
    }
}
