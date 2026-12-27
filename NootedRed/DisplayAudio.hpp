#pragma once
#include <RadeonImage.hpp>

namespace DisplayAudio
{
    using Window = RadeonImage::Window;
    constexpr UInt32 Ports = 6;
    constexpr UInt32 Invalid = ~UInt32{0};
    constexpr char Report[] = "__ZN35AMDRadeonX6000_AmdRadeonFramebuffer27reportCapabilities_LinkInfoEv";

    struct Layout
    {
        UInt32 signal, link, flags, count, modes, disabled;
        UInt32 links, linkCount, streamCount, status, stride, endpoint;
        UInt32 edidLength, edid, capacity;
        UInt32 controller, helper, dal, coreOffset;
        UInt32 pins[Ports];

        const void* displayCore(const void* fb) const
        {
            auto* owner = RadeonImage::read<const void*>(fb, controller);
            auto* service = owner ? RadeonImage::read<const void*>(owner, helper) : nullptr;
            auto* object = service ? RadeonImage::read<const void*>(service, dal) : nullptr;
            return object ? RadeonImage::read<const void*>(object, coreOffset) : nullptr;
        }

        UInt32 pin(UInt32 value) const
        {
            for (UInt32 i = 0; i < Ports; ++i) {
                if (pins[i] == value) { return i; }
            }
            return Invalid;
        }

        bool external(const void* stream) const
        {
            switch (RadeonImage::read<UInt32>(stream, signal)) {
                case 0x04: case 0x20: case 0x40: case 0x100: case 0x400: return true;
                default: return false;
            }
        }

        // 从 DC 成功返回前写入的 stream_status.audio_inst 取值，避免假设 DIG、发射器和端点编号相同。
        bool assigned(const void* dc, const void* context, const void* stream, UInt32& port, UInt32& audio) const
        {
            const auto n = RadeonImage::read<UInt32>(dc, linkCount);
            const auto m = RadeonImage::read<UInt8>(context, streamCount);
            if (!n || n > Ports || !m || m > Ports) { return false; }
            const auto target = RadeonImage::read<const void*>(stream, link);
            if (!target) { return false; }
            port = Invalid;
            for (UInt32 i = 0; i < n; ++i) {
                if (RadeonImage::read<const void*>(dc, links + i * sizeof(void*)) == target) {
                    if (port != Invalid) { return false; }
                    port = i;
                }
            }
            if (port == Invalid) { return false; }
            bool found = false;
            audio = Invalid;
            for (UInt32 i = 0; i < m; ++i) {
                const auto other = RadeonImage::read<const void*>(context, i * sizeof(void*));
                if (other == stream) {
                    if (found) { return false; }
                    found = true;
                    audio = RadeonImage::read<UInt32>(context, status + i * stride + endpoint);
                }
                else if (other && RadeonImage::read<const void*>(other, link) == target) {
                    // 同一物理口有多个 MST 流，单个 framebuffer 属性不能区分它们。
                    audio = Invalid;
                    return true;
                }
            }
            return found && (audio < Ports || audio == Invalid);
        }
    };

    inline bool resolveMap(Window code, Window image, Layout& l)
    {
        auto* check = RadeonImage::match(code, "\x80\xBB????\0\x4E\x8B\x44\x2F?\x74\x0E\x4D\x85\xC0");
        auto* signal = RadeonImage::match(code, "\x41\x8B\x80????\x8D\x48\xFC\x83\xF9\x3C\x77\x10\x48\xBA"
                                                "\x01\0\0\x10\0\0\0\x10\x48\x0F\xA3\xCA");
        auto* kind = RadeonImage::match(code, "\x8B\x8B????\x81\xF9\0\x04\0\0\x74\x08\x81\xF9\0\x01\0\0");
        auto* formats = RadeonImage::match(code, "\x83\xBB????\0\x74?\x80\xBB????\0\x74?\x41\x8B\x54\x24?");
        auto* streams = RadeonImage::match(code, "\x41\x0F\xB6\x8E????\x48\x85\xC9\x74\x18\x49\x8D\x46?\x31\xD2"
                                                 "\x49\x39\x1C\xD6\x74?\x48\xFF\xC2\x48\x83\xC0?\x48\x39\xD1\x75\xEE");
        auto* success = RadeonImage::match(code, "\x4A\x8B\x8C\x2F????\x48\x85\xC9\x74\x05\x8B\x49?\xEB\x05\xB9"
                                                 "\xFF\xFF\xFF\xFF\x89\x48?\xB8\x01\0\0\0\xE9");
        auto* link = RadeonImage::match(code, "\x4C\x8B\x63?\x49\x8B\xBC\x24????\x48\x8B\x07\xFF\x90");
        auto* list = RadeonImage::match(image, "\x48\x8B\x87????\x83\x78?\0\x0F\x84????\x48\x89\xF3\x49\x89\xFE"
                                               "\x48\x83\xC3\x26\x45\x31\xFF\x4A\x8B\x84\xF8????\x48\x8B\x80????"
                                               "\x8B\x40?\x89\x43\xDA\x49\x8B\x86????\x4A\x8B\x84\xF8????\x48\x8B\x88????");
        if (!check || !signal || !kind || !formats || !streams || !success || !link || !list
            || RadeonImage::read<UInt32>(kind, 2) != RadeonImage::read<UInt32>(signal, 3)
            || !(link < kind && kind < check && check < signal && signal < formats && formats < streams && streams < success)
            || formats[8] != formats[17] + 9 || check[11] != sizeof(void*)
            || RadeonImage::read<UInt32>(link, 8) != RadeonImage::read<UInt32>(list, 41)
            || RadeonImage::read<UInt32>(list, 41) != RadeonImage::read<UInt32>(list, 69)
            || RadeonImage::read<UInt32>(list, 34) != RadeonImage::read<UInt32>(list, 62)) { return false; }
        l.coreOffset = RadeonImage::read<UInt32>(list, 3);
        if (l.coreOffset != RadeonImage::read<UInt32>(list, 54) || l.coreOffset < sizeof(void*) || l.coreOffset > 0x1000
            || l.coreOffset % 8) { return false; }
        l.link = link[3];
        l.links = RadeonImage::read<UInt32>(list, 34);
        l.linkCount = list[9];
        l.signal = RadeonImage::read<UInt32>(signal, 3);
        l.disabled = RadeonImage::read<UInt32>(check, 2);
        l.count = RadeonImage::read<UInt32>(formats, 2);
        l.flags = RadeonImage::read<UInt32>(formats, 11);
        l.streamCount = RadeonImage::read<UInt32>(streams, 4);
        l.status = streams[16];
        l.stride = streams[31];
        l.endpoint = success[25];
        return l.link == sizeof(void*) && l.links >= 0x100 && l.links <= 0x800 && !(l.links % sizeof(void*))
            && l.linkCount >= 4 && l.linkCount <= 0x7C && !(l.linkCount % 4)
            && l.status == Ports * sizeof(void*) && l.stride >= 16 && l.stride < 128 && !(l.stride % 4)
            && l.endpoint >= 8 && l.endpoint + 4 <= l.stride && !(l.endpoint % 4)
            && l.streamCount == l.status + Ports * l.stride && l.signal < 0x800 && !(l.signal % 4)
            && l.flags >= 0x100 && l.flags < l.count && l.count < l.disabled && l.disabled < l.signal;
    }

    inline bool resolveEDID(Window image, Layout& l)
    {
        auto* raw = RadeonImage::match(image, "\x48\x8D\x42?\x48\x89\x45\xC8\x48\x8D\x42?\x48\x89\x45\xC0\x48\x81\xC3????"
                                              "\x49\x8B\xBE????\xE8????\x48\x8B\x4D\xC8\x89\x01\x85\xC0");
        auto* sink = image.find("\x48\x89\xC3\x4C\x89\x30\x4C\x89\xF7\xE8");
        if (!raw || !sink) { return false; }
        l.edidLength = raw[3];
        l.edid = raw[11];
        l.capacity = RadeonImage::read<UInt32>(raw, 19) - l.edid;
        const auto remain = image.size - static_cast<size_t>(sink - image.data);
        Window init{sink, remain < 0x200 ? remain : 0x200};
        auto* converter = RadeonImage::match(init, "\x41\x8A\x86????\x88\x83????\x41\x8A\x86????\x88\x83????\x41\x8A\x86");
        auto* copy = RadeonImage::match(init, "\x88\x8C\xC3????\x41\x0F\xB6\x8C\x86????\x89\x8C\xC3????"
                                              "\x41\x8A\x8C\x86????\x88\x8C\xC3????\x41\x8A\x8C\x86????\x88\x8C\xC3????"
                                              "\x48\xFF\xC0\x45\x8B\xBE????\x4C\x39\xF8\x72\xB4\x44\x89\xBB????");
        auto* speaker = RadeonImage::match(init, "\x41\x0F\xB7\x86????\x89\x83????\x41\x0F\xB7\x86????\x89\x83????"
                                                 "\x41\x8A\x86????\x88\x83????");
        if (!converter || !copy || !speaker || !(converter < copy && copy < speaker)) { return false; }
        l.modes = RadeonImage::read<UInt32>(copy, 19);
        return l.edidLength == sizeof(UInt32) && l.edid == l.edidLength + sizeof(UInt32)
            && l.capacity == 2048 && RadeonImage::read<UInt32>(speaker, 4) == l.edid + l.capacity
            && RadeonImage::read<UInt32>(converter, 9) == l.disabled && RadeonImage::read<UInt32>(speaker, 37) == l.flags
            && RadeonImage::read<UInt32>(copy, 71) == l.count && !(l.count % 4) && l.modes == l.count + 4
            && l.modes + 8 * 8 <= l.disabled && RadeonImage::read<UInt32>(copy, 3) == l.modes + 4
            && RadeonImage::read<UInt32>(copy, 34) == l.modes + 5 && RadeonImage::read<UInt32>(copy, 49) == l.modes + 6;
    }

    inline UInt8* resolve(const RadeonImage::Resolver& resolver, Layout& l)
    {
        Window image{reinterpret_cast<UInt8*>(resolver.image.start), resolver.image.size};
        const auto report = resolver.method(Report);
        if (!report.data) { return nullptr; }
        auto* owner = RadeonImage::match(report, "\x0F\xB6\xB0????\x48\x8B\xBB????\x48\x8B\x07\xFF\x90????\x49\x89\xC6");
        auto* helper = RadeonImage::match(resolver.method("__ZNK34AMDRadeonX6000_AmdRadeonController6getDalEv"),
                                                          "\x55\x48\x89\xE5\x48\x8B\x87????\x5D\xC3");
        auto* dal = RadeonImage::match(resolver.method("__ZN27AMDRadeonX6000_AmdDalHelper6getDalEv"),
                                                       "\x55\x48\x89\xE5\x48\x8B\x47?\x5D\xC3");
        if (!owner || !helper || !dal) { return nullptr; }
        l.controller = RadeonImage::read<UInt32>(owner, 10);
        l.helper = RadeonImage::read<UInt32>(helper, 7);
        l.dal = dal[7];
        if (l.controller < 0x100 || l.controller > 0xFFF8 || l.controller % 8
            || l.helper < 0x100 || l.helper > 0xFFF8 || l.helper % 8 || !l.dal || l.dal > 0x78 || l.dal % 8) {
            return nullptr;
        }
        auto* lookup = RadeonImage::match(report, "\x31\xC9\x83\xF8\x09\x77\x0C??\x48\x8D\x0D????\x8B\x0C\x81");
        auto* prop = RadeonImage::match(report, "\x48\x8D\x35????\x48\x8D\x55\xD0\x48\x89\xDF\xB9\x04\0\0\0\xFF\x90");
        auto* port = RadeonImage::match(report, "\x48\x8D\x35????\x48\x89\xDF\x4C\x89\xFA\xB9\x20\0\0\0\xFF\x90");
        if (!lookup || !prop || !port || lookup >= prop || prop >= port) { return nullptr; }
        auto* portName = image.relative(port + 3);
        if (!image.covers(portName, sizeof("port-number")) || memcmp(portName, "port-number", sizeof("port-number"))) {
            return nullptr;
        }
        auto* pins = image.relative(lookup + 12);
        auto* name = image.relative(prop + 3);
        if (!image.covers(pins, sizeof(l.pins)) || !image.covers(name, sizeof("audio-codec-info"))
            || memcmp(name, "audio-codec-info", sizeof("audio-codec-info"))) { return nullptr; }
        memcpy(l.pins, pins, sizeof(l.pins));
        for (UInt32 i = 0; i < Ports; ++i) {
            if (l.pins[i] != (0x100U | ((3U + i * 2) << 16))) { return nullptr; }
        }
        auto* entry = image.find("\x55\x48\x89\xE5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x83\xEC\x58"
                                 "\x48\x89\xD3\x49\x89\xF6\x49\x89\xFC");
        if (!entry || !resolveMap(resolver.image.method(reinterpret_cast<mach_vm_address_t>(entry), 0x800), image, l)
            || !resolveEDID(image, l)) { return nullptr; }
        return entry;
    }

    struct Mode
    {
        UInt32 format;
        UInt8 channels, rates, detail, reserved;
    };
    static_assert(sizeof(Mode) == 8);

    struct Audio
    {
        UInt8 flags;
        UInt32 count;
        Mode modes[8];

        static bool checksum(const UInt8* block)
        {
            UInt8 sum = 0;
            for (unsigned i = 0; i < 128; ++i) { sum += block[i]; }
            return sum == 0;
        }

        bool parse(const UInt8* bytes, UInt32 length)
        {
            constexpr UInt8 header[] = {0, 255, 255, 255, 255, 255, 255, 0};
            if (!bytes || length < 256 || length > 2048 || length % 128 || memcmp(bytes, header, sizeof(header))
                || !checksum(bytes) || (bytes[126] + 1U) * 128 != length) { return false; }
            for (UInt32 offset = 128; offset < length; offset += 128) {
                const auto* ext = bytes + offset;
                if (ext[0] != 2 || ext[1] < 3) { continue; }
                if (!checksum(ext) || ext[2] > 127 || (ext[2] && ext[2] < 4)) { return false; }
                flags |= ext[3] & 0x40 ? 0x80 : 0;
                for (unsigned i = 4; i < ext[2];) {
                    const auto tag = ext[i] >> 5;
                    const auto size = ext[i++] & 31U;
                    if (i + size > ext[2]) { return false; }
                    if (tag == 1) {
                        if (!size || size % 3) { return false; }
                        for (unsigned j = i; j < i + size && count < 8; j += 3) {
                            const auto format = (ext[j] >> 3) & 15U;
                            const auto rates = static_cast<UInt8>(ext[j + 1] & 127);
                            if (!format || format == 15 || !rates || (format == 1 && !(ext[j + 2] & 7))) { continue; }
                            modes[count++] = {format, static_cast<UInt8>(1 + (ext[j] & 7)), rates, ext[j + 2], 0};
                        }
                    }
                    else if (tag == 4 && size == 3) { flags |= ext[i] & 0x7F; }
                    i += size;
                }
            }
            if (!count && !(flags & 0x80)) { return false; }
            if (!count) { modes[count++] = {1, 2, 7, 1, 0}; }
            if (!(flags & 0x7F)) { flags |= 1; }
            return true;
        }
    };

    struct Fallback
    {
        UInt8 savedFlags, savedDisable;
        UInt32 savedCount, added;
        Mode saved[8];

        bool prepare(const Layout& l, UInt8* stream)
        {
            savedFlags = stream[l.flags];
            savedCount = RadeonImage::read<UInt32>(stream, l.count);
            savedDisable = stream[l.disabled];
            if (savedCount > 16 || savedDisable > 1 || (savedFlags && savedCount && !savedDisable)) { return false; }
            const auto* sink = RadeonImage::read<const UInt8*>(stream, 0);
            if (!sink) { return false; }
            const auto length = RadeonImage::read<UInt32>(sink, l.edidLength);
            Audio info{};
            if (length > l.capacity || !info.parse(sink + l.edid, length)) { return false; }
            if (!savedFlags) { stream[l.flags] = info.flags; }
            if (!savedCount) {
                added = info.count;
                memcpy(saved, stream + l.modes, added * sizeof(Mode));
                memcpy(stream + l.modes, info.modes, added * sizeof(Mode));
                memcpy(stream + l.count, &added, sizeof(added));
            }
            stream[l.disabled] = 0;
            return true;
        }

        void restore(const Layout& l, UInt8* stream) const
        {
            stream[l.flags] = savedFlags;
            stream[l.disabled] = savedDisable;
            if (added) {
                memcpy(stream + l.modes, saved, added * sizeof(Mode));
                memcpy(stream + l.count, &savedCount, sizeof(savedCount));
            }
        }
    };

    void install(const RadeonImage::Resolver& resolver, UInt32 major, bool disabled);
}

namespace HDMIWake
{
    bool install(const RadeonImage::Resolver& resolver);
    bool installAudio(const RadeonImage::Resolver& resolver);
}
