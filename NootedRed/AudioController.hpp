#pragma once
#include <RadeonImage.hpp>

namespace AudioController
{
    using Window = RadeonImage::Window;
    using Address = mach_vm_address_t;
    constexpr char Probe[] = "__ZN21AppleGFXHDAController5probeEP9IOServicePi";
    constexpr char Group[] = "__ZN31AppleGFXHDAFunctionGroupFactory27createAppleHDAFunctionGroupEP11DevIdStruct";
    constexpr char Widget[] = "__ZN24AppleGFXHDAWidgetFactory20createAppleHDAWidgetEP11DevIdStruct";
    constexpr UInt16 Raven = 0x15DE, Renoir = 0x1637, Compatible = 0xAAE0;
    constexpr UInt32 Codec = 0x1002AA01;

    struct Profile
    {
        UInt16 vendor, device;
        UInt8 data[40];
    };
    static_assert(sizeof(Profile) == 44);
    constexpr size_t MaxProfiles = 32;
    inline Profile profiles[MaxProfiles + 2]{};
    inline void* (*createGroup)(void*){};

    // 只调整 local_start 刚建立的私有 DevIdStruct。原生工厂和后续 initForNodeID 使用同一个结构。
    inline void* selectProfile(void* device)
    {
        if (device && RadeonImage::read<UInt32>(device, 0) == Codec) {
            const auto id = RadeonImage::read<UInt32>(device, 8);
            if (id == Raven || id == Renoir) {
                const UInt32 alias = Compatible;
                memcpy(static_cast<UInt8*>(device) + 8, &alias, sizeof(alias));
            }
        }
        return createGroup(device);
    }

    inline bool factory(Window image, Window method, Address meta)
    {
        if (!method.data || !meta || !RadeonImage::match(method, "\x3D\x01\xAA\x02\x10\x75?\x8B\x47\x08")) { return false; }
        auto* cmp = method.find("\x3D\xE0\xAA\0\0\x74");
        if (!cmp || !method.covers(cmp, 7) || cmp[6] >= 128 || !method.covers(cmp, 14 + cmp[6])) { return false; }
        auto* load = cmp + 7 + cmp[6];
        if (memcmp(load, "\x48\x8D\x05", 3)) { return false; }
        auto* pointer = image.relative(load + 3);
        return image.covers(pointer, sizeof(Address)) && RadeonImage::read<Address>(pointer, 0) == meta;
    }

    struct Plan
    {
        UInt8 *tableRef, *limit, *rirb, *groupRef;
        UInt32 count, compatible;
        SInt32 tableDelta, groupDelta;

        bool operator==(const Plan&) const = default;

        static bool displacement(UInt8* operand, Address destination, SInt32& delta)
        {
            const auto next = reinterpret_cast<Address>(operand + 4);
            delta = static_cast<SInt32>(destination - next);
            return next + static_cast<Address>(delta) == destination;
        }

        bool locate(Window image, Window probe, Window start, Window group, Window widget, Address tahiti, Address aaa0)
        {
            if (!probe.data || !start.data || !factory(image, group, tahiti) || !factory(image, widget, aaa0)) {
                return false;
            }
            auto* call = RadeonImage::match(start, "\x4C\x89\xFF\xE8????\x48\x89\x83????\x48\x85\xC0\x0F\x84");
            auto* init = RadeonImage::match(start, "\x4C\x8B\x10\x48\x89\xC7\x48\x89\xDA\x48\x89\xD9\x4D\x89\xF8\x41\xFF\x92");
            if (!call || !init || init <= call || init - call > 96 || image.relative(call + 4) != group.data) {
                return false;
            }
            groupRef = call + 4;
            if (!displacement(groupRef, reinterpret_cast<Address>(selectProfile), groupDelta)) { return false; }

            // Sonoma 以有符号下标扫描，后续版本以字节数扫描。保留全部原表项及其顺序。
            auto* index = RadeonImage::match(probe, "\x48\xC7\xC1\xFB\xFF\xFF\xFF\x48\x8D\x05????\x45\x31\xFF\x4C\x8B\x75\xD0"
                                                    "\x0F\xB7\x30\x39\xF2\x75\x0C\x0F\xB7\x70\x02\x39\xB3????\x74\x1A"
                                                    "\x48\xFF\xC1\x48\x83\xC0\x2C\x48\x83\xF9?\x75\xE0");
            auto* bytes = RadeonImage::match(probe, "\x45\x31\xFF\x48\x8D\x05????\x31\xC9\x4C\x8B\x75\xD0\x0F\xB7\x34\x01"
                                                    "\x39\xF2\x75\x12\x0F\xB7\x74\x01\x02\x39\xB3????\x74\x1F\x66\x85\xF6\x74\x1A"
                                                    "\x48\x83\xC1\x2C\x48\x81\xF9????\x75\xD9");
            if (!!index == !!bytes) { return false; }
            if (index) {
                tableRef = index + 10;
                limit = index + 50;
                count = *limit + 5U;
                auto* check = RadeonImage::match(probe, "\x48\x83\xF9?\x0F\x92\x83????\x83\xC1\x05\x66\x83\xF9\x07");
                if (!check || check[3] != *limit || check < limit) { return false; }
                rirb = check + 3;
            }
            else {
                tableRef = bytes + 6;
                limit = bytes + 49;
                const auto length = RadeonImage::read<UInt32>(limit, 0);
                if (length % sizeof(Profile)) { return false; }
                count = length / sizeof(Profile);
            }
            auto* table = image.relative(tableRef);
            if (count < 6 || count > MaxProfiles || !image.covers(table, count * sizeof(Profile))
                || !displacement(tableRef, reinterpret_cast<Address>(profiles), tableDelta)) { return false; }
            compatible = ~UInt32{0};
            for (UInt32 i = 0; i < count; ++i) {
                const auto row = RadeonImage::read<Profile>(table, i * sizeof(Profile));
                if (row.vendor != 0x1002) { continue; }
                if (!row.device || row.device == Raven || row.device == Renoir) { return false; }
                if (row.device == Compatible) {
                    if (compatible != ~UInt32{0} || RadeonImage::read<UInt32>(row.data, 0) != 1 || row.data[5] != 1) { return false; }
                    compatible = i;
                }
            }
            return compatible != ~UInt32{0};
        }

        void apply(Window image, Window group) const
        {
            memcpy(profiles, image.relative(tableRef), count * sizeof(Profile));
            profiles[count] = profiles[count + 1] = profiles[compatible];
            profiles[count].device = Raven;
            profiles[count + 1].device = Renoir;
            createGroup = reinterpret_cast<decltype(createGroup)>(group.data);
            memcpy(tableRef, &tableDelta, sizeof(tableDelta));
            if (rirb) { *limit = *rirb = static_cast<UInt8>(count + 2 - 5); }
            else {
                const UInt32 length = static_cast<UInt32>((count + 2) * sizeof(Profile));
                memcpy(limit, &length, sizeof(length));
            }
            memcpy(groupRef, &groupDelta, sizeof(groupDelta));
        }
    };

    inline bool install(const RadeonImage::Resolver& resolver)
    {
        const auto probe = resolver.method(Probe);
        const auto start = resolver.method("__ZN17AppleGFXHDADriver11local_startEP9IOService", 0x800);
        const auto group = resolver.method(Group);
        const auto widget = resolver.method(Widget);
        const auto tahiti = resolver.symbol("__ZN34AppleGFXHDAFunctionGroupATI_Tahiti10gMetaClassE");
        const auto aaa0 = resolver.symbol("__ZN26AppleGFXHDAWidget_1002AAA010gMetaClassE");
        Window image{reinterpret_cast<UInt8*>(resolver.image.start), resolver.image.size};
        Plan plan{};
        return resolver.install([&] {
            Plan next{};
            if (!next.locate(image, probe, start, group, widget, tahiti, aaa0) || (plan.limit && next != plan)) {
                return false;
            }
            plan = next;
            return true;
        }, [&] { plan.apply(image, group); });
    }
}
