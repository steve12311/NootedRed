#pragma once

#include <GPUDriversAMD/CAIL/ASICCaps.hpp>
#include <RadeonImage.hpp>

namespace FramebufferCaps
{
    // IRQMgrCallbacks 没有提供 PCI 对象，必须同时匹配驱动查询的五个字段。
    inline bool assign(void* callbacks, const CAILAsicCapsEntry& entry)
    {
        if (!callbacks || !entry.ddiCaps || RadeonImage::read<UInt32>(callbacks, 0x20) != entry.familyId
            || RadeonImage::read<UInt32>(callbacks, 0x18) != entry.deviceId
            || RadeonImage::read<UInt32>(callbacks, 0x1C) != entry.revision
            || RadeonImage::read<UInt32>(callbacks, 0x24) != entry.extRevision
            || RadeonImage::read<UInt8>(callbacks, 0x2B) != entry.pciRevision)
        {
            return false;
        }
        memcpy(static_cast<UInt8*>(callbacks) + 0x10, &entry.ddiCaps, sizeof(entry.ddiCaps));
        return true;
    }

    // 由调用方确认结果槽位和返回值，再交叉核对查询循环、表地址和字段偏移。
    inline UInt8* lookup(RadeonImage::Window image, const CAILAsicCapsEntry* table)
    {
        auto* caller = RadeonImage::match(image, "\x48\x89\xC3\x48\x8B\x40\x10\x48\x85\xC0\x75\x10"
                                                 "\x48\x89\xDF\xE8????\x84\xC0\x74?\x48\x8B\x43\x10"
                                                 "\x4C\x89\xF1\x48\xC1\xE9\x05\x8B\x04\x88");
        if (!caller || !table) { return nullptr; }
        auto* method = image.relative(caller + 16);
        if (!image.covers(method, 0x6B) || image.relative(method + 14) != reinterpret_cast<const UInt8*>(table)) {
            return nullptr;
        }
        const RadeonImage::Window body{method, 0x6B};
        if (body.find("\x55\x48\x89\xE5\x53\x50\x8B\x4F\x20\x31\xD2\x48\x8D\x05") != method
            || RadeonImage::match(body, "\x48\x83\xC2\x28\x48\x81\xFA????\x74\x43"
                                        "\x39\x0C\x02\x75\xEE\x8B\x74\x02\x04\x3B\x77\x18\x75\xE5"
                                        "\x8B\x74\x02\x0C\x3B\x77\x24\x75\xDC\x8B\x74\x02\x08\x3B\x77\x1C"
                                        "\x75\xD3\x8B\x74\x02\x10\x83\xFE\xFF\x74\x0A\x44\x0F\xB6\x47\x2B"
                                        "\x44\x39\xC6\x75\xC0\x48\x8B\x44\x02\x18\x48\x89\x47\x10\xB3\x01")
                   != method + 0x20)
        {
            return nullptr;
        }
        const auto bytes = RadeonImage::read<UInt32>(method, 0x27);
        return bytes && !(bytes % sizeof(*table)) && image.covers(reinterpret_cast<const UInt8*>(table), bytes)
                   ? method
                   : nullptr;
    }
}
