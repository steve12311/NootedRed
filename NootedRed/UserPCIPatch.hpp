#pragma once

#include <IOKit/IOTypes.h>
#include <stddef.h>

namespace UserPCIPatch
{
    template<size_t Count>
    constexpr bool supports(const UInt32 (&devices)[Count], UInt32 deviceID)
    {
        for (auto supported : devices) {
            if (supported == deviceID) { return true; }
        }
        return false;
    }

    inline void bind(UInt8* bytes, UInt32 offset, UInt32 deviceID)
    {
        bytes[offset]     = static_cast<UInt8>(deviceID);
        bytes[offset + 1] = static_cast<UInt8>(deviceID >> 8);
    }
}
