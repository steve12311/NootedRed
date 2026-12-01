// 只匹配当前校验页内的完整修复块；不读取文件、相邻页或相对引用的目标内存。
#pragma once
#include <UserOpenGLData.hpp>
#include <GFX9Topology.hpp>
#include <VPF/GLManifestData.hpp>

namespace UserOpenGLResolver
{

    constexpr UInt32 PageSize    = 4096;
    constexpr UInt64 MaxFileSize = 32 * 1024 * 1024;

    class Prepared
    {
        const UserOpenGLData::Device* device_{nullptr};
        GFX9Topology::Payload replacement_{};

    public:
        bool prepare(const UserOpenGLData::Device& device)
        {
            device_ = nullptr;
            const auto& function = device.resolver->functions[0];
            const auto  start    = device.resolver->locations[0].offset;
            const auto& patch    = device.patches[0];
            const auto* evidence = VPF::GLManifestData::find(device.major, device.deviceID, 0);
            if (!evidence || evidence->blockSize != patch.size || patch.size != sizeof(replacement_)
                || evidence->instructionOffset != start
                || !GFX9Topology::prepare(static_cast<UInt16>(device.deviceID), function.patchedRefs[0].offset - start,
                                         function.patchedRefs[1].offset - start, replacement_)
                || VPF::GLManifestData::digest(patch.original, patch.size, function.originalRefs,
                                               function.originalCount, start) != evidence->originalDigest
                || VPF::GLManifestData::digest(replacement_, patch.size, function.patchedRefs,
                                               function.patchedCount, start) != evidence->patchedDigest)
            {
                return false;
            }
            device_ = &device;
            return true;
        }

        const UserOpenGLData::Device* device() const { return device_; }
        const GFX9Topology::Payload& replacement() const { return replacement_; }
    };

    struct Resolved
    {
        GFX9Topology::Payload original, patched;
        UInt32 offset, size;
        bool   dynamic, alreadyPatched;
    };

    inline bool matchesTail(const UserOpenGLData::Device& device, UInt32 kind, const UInt8* bytes, UInt64 address,
                            const UInt8* expected, bool patched)
    {
        const auto& patch    = device.patches[kind];
        const auto& fn       = device.resolver->functions[kind];
        const auto  start    = device.resolver->locations[kind].offset;
        const auto* refs     = patched ? fn.patchedRefs : fn.originalRefs;
        const auto  count    = patched ? fn.patchedCount : fn.originalCount;
        for (UInt32 i = sizeof(UInt64); i < patch.size; ++i) {
            if (!UserCacheResolver::skipped(start + i, refs, count) && bytes[i] != expected[i]) { return false; }
        }
        for (UInt32 r = 0; r < count; ++r) {
            UInt64 target;
            if (refs[r].indirect || refs[r].offset < start || refs[r].offset - start > patch.size - 4
                || !UserSharedCache::relativeTarget(address, refs[r].offset - start, bytes, target)
                || target != refs[r].rva)
            {
                return false;
            }
        }
        return true;
    }

    __attribute__((noinline)) inline bool resolvePage(const Prepared& prepared, const UInt8* bytes,
                                                      UInt64 fileOffset, UInt32 kind, Resolved& output)
    {
        const auto* device = prepared.device();
        if (!device || !bytes || kind != 0 || (fileOffset & (PageSize - 1)) || fileOffset > MaxFileSize - PageSize) {
            return false;
        }
        const auto& patch = device->patches[kind];
        const auto& replacement = prepared.replacement();

        UInt32 found = PageSize;
        bool alreadyPatched = false;
        // 先用内联 8 字节比较筛掉不可能的位置；-fno-builtin 下 memcmp 是外部调用。
        UInt64 nativeHead, patchedHead;
        __builtin_memcpy(&nativeHead, patch.original, sizeof(nativeHead));
        __builtin_memcpy(&patchedHead, replacement, sizeof(patchedHead));
        for (UInt32 offset = 0; offset <= PageSize - patch.size; ++offset) {
            UInt64 head;
            __builtin_memcpy(&head, bytes + offset, sizeof(head));
            const auto address = fileOffset + offset;
            const bool native =
                head == nativeHead && matchesTail(*device, kind, bytes + offset, address, patch.original, false);
            const bool patched =
                !native && head == patchedHead && matchesTail(*device, kind, bytes + offset, address, replacement, true);
            if (!native && !patched) { continue; }
            if (found != PageSize) { return false; }
            found          = offset;
            alreadyPatched = patched;
        }
        if (found == PageSize) { return false; }

        output.offset         = found;
        output.size           = patch.size;
        output.dynamic        = true;
        output.alreadyPatched = alreadyPatched;
        memcpy(output.original, bytes + found, patch.size);
        memcpy(output.patched, replacement, patch.size);
        const auto& fn    = device->resolver->functions[kind];
        const auto  start = device->resolver->locations[kind].offset;
        for (UInt32 r = 0; r < fn.patchedCount; ++r) {
            const auto& ref = fn.patchedRefs[r];
            if (ref.indirect || ref.offset < start || ref.offset - start > patch.size - 4
                || !UserSharedCache::setRelative(output.patched, ref.offset - start, fileOffset + found, ref.rva))
            {
                return false;
            }
        }
        return true;
    }

}    // namespace UserOpenGLResolver
