#pragma once
#include <Headers/kern_mach.hpp>
#include <PenguinWizardry/PatcherPlus.hpp>

struct RadeonImage
{
    using Address = mach_vm_address_t;
    Address start;
    size_t size;

    bool contains(Address address, size_t length) const
    {
        return start && start <= ~Address{0} - size && length <= size
            && address >= start && address - start <= size - length;
    }

    struct Window
    {
        UInt8* data;
        size_t size;

        bool covers(const UInt8* p, size_t length) const
        {
            return RadeonImage{reinterpret_cast<Address>(data), size}.contains(reinterpret_cast<Address>(p), length);
        }

        UInt8* unique(const void* pattern, size_t length, const UInt8* mask = nullptr) const
        {
            size_t offset = 0;
            if (!data || !KernelPatcher::findPattern(pattern, mask, length, data, size, &offset)) { return nullptr; }
            auto next = offset + 1;
            return KernelPatcher::findPattern(pattern, mask, length, data, size, &next) ? nullptr : data + offset;
        }

        template<size_t N>
        UInt8* find(const char (&pattern)[N]) const { return unique(pattern, N - 1); }

        template<size_t N>
        UInt8* find(const UInt8 (&pattern)[N]) const { return unique(pattern, N); }

        UInt8* relative(const UInt8* operand) const
        {
            if (!covers(operand, sizeof(SInt32))) { return nullptr; }
            SInt32 displacement;
            memcpy(&displacement, operand, sizeof(displacement));
            const auto offset = static_cast<int64_t>(operand - data) + 4 + displacement;
            return offset >= 0 && static_cast<size_t>(offset) < size ? data + offset : nullptr;
        }
    };

    // 仅匹配带栈帧的 x86_64 方法。遇到下一个栈帧序言就停止搜索。
    Window method(Address address, size_t limit = 0x400) const
    {
        constexpr UInt8 prologue[] = {0x55, 0x48, 0x89, 0xE5};
        if (!contains(address, sizeof(prologue))) { return {}; }
        auto* data = reinterpret_cast<UInt8*>(address);
        if (memcmp(data, prologue, sizeof(prologue))) { return {}; }
        const auto available = size - (address - start);
        const size_t bound = available < limit ? available : limit;
        size_t next = sizeof(prologue);
        if (KernelPatcher::findPattern(prologue, nullptr, sizeof(prologue), data, bound, &next)) {
            return {data, next};
        }
        return {data, bound};
    }

    // 与 RuntimeVFT 一样从地址点读到首个空槽。拒绝越界、缺少终止槽或方法重复的虚表。
    template<typename Match>
    Address* uniqueSlot(Address table, Match match) const
    {
        if (table % sizeof(Address)) { return nullptr; }
        Address* result = nullptr;
        for (size_t i = 0; i < 512; ++i) {
            if (!contains(table, (i + 1) * sizeof(Address))) { return nullptr; }
            auto* slot = reinterpret_cast<Address*>(table) + i;
            if (!*slot) { return result; }
            if (!match(*slot)) { continue; }
            if (result) { return nullptr; }
            result = slot;
        }
        return nullptr;
    }

    Address* slot(Address table, Address method) const
    {
        return uniqueSlot(table, [=](Address entry) { return entry == method; });
    }

    template<typename T>
    static T read(const void* base, size_t offset)
    {
        T value;
        memcpy(&value, static_cast<const UInt8*>(base) + offset, sizeof(value));
        return value;
    }

    // '?' 只匹配指令中的位移或立即数。各字段在匹配后还要与生产或消费它的另一处指令核对。
    template<size_t N>
    static UInt8* match(Window window, const char (&pattern)[N])
    {
        UInt8 bytes[N - 1], mask[N - 1];
        for (size_t i = 0; i < N - 1; ++i) {
            mask[i] = pattern[i] == '?' ? 0 : 0xFF;
            bytes[i] = static_cast<UInt8>(pattern[i]) & mask[i];
        }
        return window.unique(bytes, N - 1, mask);
    }

    struct Resolver;
};

struct RadeonImage::Resolver
{
    KernelPatcher& patcher;
    size_t id;
    RadeonImage image;

    Address symbol(const char* name) const
    {
        Address address = 0;
        PenguinWizardry::PatternSolveRequest request{name, address};
        if (!image.contains(image.start, 1) || !request.solve(patcher, id, image.start, image.size)) {
            patcher.clearError();
            return 0;
        }
        return image.contains(address, 1) ? address : 0;
    }

    Window method(const char* name, size_t limit = 0x400) const { return image.method(symbol(name), limit); }

    Address table(const char* name) const
    {
        const auto base = symbol(name);
        return image.contains(base, 3 * sizeof(Address)) ? base + 2 * sizeof(Address) : 0;
    }

    template<typename Verify, typename Write>
    static bool install(Verify verify, Write write)
    {
        if (!verify() || MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS) {
            return false;
        }
        const bool valid = verify();
        if (valid) { write(); }
        MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
        return valid;
    }
};
