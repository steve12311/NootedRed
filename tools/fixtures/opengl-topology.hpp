#pragma once
#include <UserOpenGLResolver.hpp>
#include <cassert>

inline void referenceOpenGLPayload(const UserOpenGLData::Device& device, GFX9Topology::Payload& payload)
{
    UserOpenGLResolver::Prepared prepared;
    assert(prepared.prepare(device));
    memcpy(payload, prepared.replacement(), sizeof(payload));
    const auto& function = device.resolver->functions[0];
    const auto start = device.resolver->locations[0].offset;
    for (UInt32 index = 0; index < function.patchedCount; ++index) {
        const auto& ref = function.patchedRefs[index];
        assert(UserSharedCache::setRelative(payload, ref.offset - start, device.patches[0].offset, ref.rva));
    }
}
