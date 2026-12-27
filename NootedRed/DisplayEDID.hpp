#pragma once
#include <RadeonImage.hpp>

namespace DisplayEDID
{
    using Window = RadeonImage::Window;
    constexpr UInt32 Ports = 6;
    constexpr UInt32 BlockSize = 128;
    constexpr UInt32 MaxCapacity = 2048;
    constexpr UInt32 Invalid = ~UInt32{0};

    constexpr char Instantiate[] = "__ZN27AMDRadeonX6000_AmdDalHelper23instantiateDalInterfaceEv";
    constexpr char Init[]        = "__ZN27AMDRadeonX6000_AmdDalHelper18initWithControllerEP35AMDRadeonX6000_IAmdRadeonController";
    constexpr char Free[]        = "__ZN27AMDRadeonX6000_AmdDalHelper4freeEv";
    constexpr char GetDal[]      = "__ZN27AMDRadeonX6000_AmdDalHelper6getDalEv";
    constexpr char GetProp[]     = "__ZN27AMDRadeonX6000_AmdDalHelper22dalGetRegistryPropertyEPvPKcS0_m";

    struct Layout
    {
        UInt32 pci, dal, coreOffset;
        UInt32 links, linkCount, linkDdc;
        UInt32 ddcLength, ddcBuffer, ddcCapacity;

        const void* pciDevice(const void* helper) const
        {
            return helper ? RadeonImage::read<const void*>(helper, pci) : nullptr;
        }

        const void* displayCore(const void* helper) const
        {
            const auto* service = helper ? RadeonImage::read<const void*>(helper, dal) : nullptr;
            return service ? RadeonImage::read<const void*>(service, coreOffset) : nullptr;
        }

        UInt32 portForDdc(const void* dc, const void* ddc) const
        {
            if (!dc || !ddc) { return Invalid; }
            const auto n = RadeonImage::read<UInt32>(dc, linkCount);
            if (!n || n > Ports) { return Invalid; }
            UInt32 matched = Invalid;
            for (UInt32 i = 0; i < n; ++i) {
                const auto* link = RadeonImage::read<const void*>(dc, links + i * sizeof(void*));
                if (link && RadeonImage::read<const void*>(link, linkDdc) == ddc) {
                    if (matched != Invalid) { return Invalid; }
                    matched = i;
                }
            }
            return matched;
        }
    };

    inline bool validLength(size_t length)
    {
        return length >= BlockSize && length <= MaxCapacity && length % BlockSize == 0;
    }

    inline bool validEDID(const UInt8* bytes, size_t length)
    {
        constexpr UInt8 header[8] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        if (!bytes || !validLength(length)) { return false; }
        if (memcmp(bytes, header, sizeof(header)) != 0) { return false; }
        const auto blocks = length / BlockSize;
        if (static_cast<size_t>(bytes[126]) + 1 != blocks) { return false; }
        for (size_t b = 0; b < blocks; ++b) {
            UInt8 sum = 0;
            for (size_t i = 0; i < BlockSize; ++i) {
                sum = static_cast<UInt8>(sum + bytes[b * BlockSize + i]);
            }
            if (sum != 0) { return false; }
        }
        return true;
    }

    inline UInt8* resolve(const RadeonImage::Resolver& resolver, Layout& l)
    {
        Window image{reinterpret_cast<UInt8*>(resolver.image.start), resolver.image.size};
        if (!image.data || !resolver.symbol(Instantiate)) { return nullptr; }

        auto* dalGetter = RadeonImage::match(resolver.method(GetDal), "\x55\x48\x89\xE5\x48\x8B\x47?\x5D\xC3");
        auto* dalFree   = RadeonImage::match(resolver.method(Free), "\x48\x8B\x7F?\x48\x85\xFF");
        auto* pciGet    = RadeonImage::match(resolver.method(GetProp), "\x48\x8B\x7F?\x48\x8B\x07\xFF\x90");
        auto* pciInit   = RadeonImage::match(resolver.method(Init), "\x48\x8B\x73?\xBF\x03\0\0\0\xE8");
        if (!dalGetter || !dalFree || !pciGet || !pciInit) { return nullptr; }

        // x86_64 的 disp8 和 add imm8 会符号扩展，只接受非负字段偏移。
        l.dal = dalGetter[7];
        l.pci = pciGet[3];
        if (!l.dal || l.dal > 0x7F || (l.dal % sizeof(void*)) != 0 || l.dal != dalFree[3]
            || !l.pci || l.pci > 0x7F || (l.pci % sizeof(void*)) != 0 || l.pci != pciInit[3] || l.dal == l.pci)
        {
            return nullptr;
        }

        auto* list = RadeonImage::match(image,
                                        "\x48\x8B\x87????\x83\x78?\0\x0F\x84????\x48\x89\xF3\x49\x89\xFE"
                                        "\x48\x83\xC3\x26\x45\x31\xFF\x4A\x8B\x84\xF8????\x48\x8B\x80????"
                                        "\x8B\x40?\x89\x43\xDA\x49\x8B\x86????\x4A\x8B\x84\xF8????\x48\x8B\x88????");
        if (!list || RadeonImage::read<UInt32>(list, 41) != RadeonImage::read<UInt32>(list, 69)
            || RadeonImage::read<UInt32>(list, 34) != RadeonImage::read<UInt32>(list, 62))
        {
            return nullptr;
        }
        l.coreOffset = RadeonImage::read<UInt32>(list, 3);
        l.linkCount  = list[9];
        l.links      = RadeonImage::read<UInt32>(list, 34);
        if (l.coreOffset != RadeonImage::read<UInt32>(list, 54) || l.coreOffset < sizeof(void*)
            || l.coreOffset > 0x1000 || (l.coreOffset % sizeof(void*)) != 0
            || l.links < 0x100 || l.links > 0x800 || (l.links % sizeof(void*)) != 0
            || l.linkCount < 4 || l.linkCount > 0x7C || (l.linkCount % 4) != 0)
        {
            return nullptr;
        }

        auto* raw = RadeonImage::match(image,
                                       "\x48\x8D\x42?\x48\x89\x45\xC8\x48\x8D\x42?\x48\x89\x45\xC0\x48\x81\xC3????"
                                       "\x49\x8B\xBE????\xE8????\x48\x8B\x4D\xC8\x89\x01\x85\xC0");
        if (!raw) { return nullptr; }
        const UInt32 sinkLenOff = raw[3];
        const UInt32 sinkBufOff = raw[11];
        const UInt32 sinkCap    = RadeonImage::read<UInt32>(raw, 19) - sinkBufOff;
        if (sinkLenOff != sizeof(UInt32) || sinkBufOff != sinkLenOff + sizeof(UInt32) || sinkCap != MaxCapacity) {
            return nullptr;
        }

        l.linkDdc = RadeonImage::read<UInt32>(raw, 26);
        if (l.linkDdc < sizeof(void*) || l.linkDdc > 0x400 || (l.linkDdc % sizeof(void*)) != 0) { return nullptr; }

        auto* readEdid = image.relative(raw + 31);
        if (!readEdid) { return nullptr; }

        const auto callerRemain = image.size - static_cast<size_t>(raw - image.data);
        Window caller{raw + 35, callerRemain > 35 ? (callerRemain - 35 < 0x100 ? callerRemain - 35 : 0x100) : 0};
        auto* reloadDdc = RadeonImage::match(caller, "\x49\x8B\xB6????\x31\xC9");
        auto* copyDdc   = RadeonImage::match(caller, "\x8B\x56?\x48\x83\xC6?\x48\x8B\x7D\xC0");
        if (!reloadDdc || !copyDdc || reloadDdc >= copyDdc
            || RadeonImage::read<UInt32>(reloadDdc, 3) != l.linkDdc)
        {
            return nullptr;
        }
        l.ddcLength = copyDdc[2];
        l.ddcBuffer = copyDdc[6];

        const auto callee = resolver.image.method(reinterpret_cast<mach_vm_address_t>(readEdid), 0x400);
        if (!callee.data) { return nullptr; }
        auto* clearBuf = RadeonImage::match(callee, "\x4C\x8D\x7B?\xBE????\x4C\x89\xFF");
        auto* storeLen = RadeonImage::match(callee, "\x44\x89\x73?\x44\x89\xF0");
        if (!clearBuf || !storeLen || clearBuf >= storeLen) { return nullptr; }

        l.ddcCapacity = RadeonImage::read<UInt32>(clearBuf, 5);
        if (clearBuf[3] != l.ddcBuffer || storeLen[3] != l.ddcLength
            || l.ddcLength < sizeof(void*) || (l.ddcLength % sizeof(UInt32)) != 0
            || l.ddcBuffer > 0x7F || l.ddcBuffer != l.ddcLength + sizeof(UInt32) || l.ddcCapacity != MaxCapacity)
        {
            return nullptr;
        }

        return readEdid;
    }

    void install(const RadeonImage::Resolver& resolver, UInt32 major, bool disabled = false);
}
