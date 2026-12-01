#pragma once
#include <IOKit/IOTypes.h>
#include <string.h>

extern "C" const UInt8 metalTopology[], metalTopologyPCI[], metalTopologyEnd[];
extern "C" const UInt8 metalTopologyRef0[], metalTopologyRef1[];

namespace GFX9Topology
{
    constexpr UInt32 Size = 281;
    using Payload = UInt8[Size];

    inline bool prepare(const UInt16 deviceID, const UInt32 firstRef, const UInt32 secondRef, Payload& payload)
    {
        const auto start = reinterpret_cast<uintptr_t>(metalTopology);
        const auto pciOffset = reinterpret_cast<uintptr_t>(metalTopologyPCI) - start;
        if (reinterpret_cast<uintptr_t>(metalTopologyEnd) - start != Size || pciOffset > Size - sizeof(deviceID)
            || reinterpret_cast<uintptr_t>(metalTopologyRef0) - start != firstRef
            || reinterpret_cast<uintptr_t>(metalTopologyRef1) - start != secondRef) {
            return false;
        }
        memcpy(payload, metalTopology, Size);
        memcpy(payload + pciOffset, &deviceID, sizeof(deviceID));
        return true;
    }
}
