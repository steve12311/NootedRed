#pragma once

#include <ASICProfile.hpp>
#include <IOKit/pci/IOPCIDevice.h>

class GPUContext
{
    friend class GPURegistry;
    GPUContext*           next{nullptr};
    IOPCIDevice*          device;
    ASICProfile::Hardware hardware;
    ASICProfile::Revision revision;
    UInt8                 pciRevision;
    UInt16                devRevision{0};
    UInt64                fbOffset{0};
    IOMemoryMap*          rmmio{nullptr};
    volatile UInt32*      rmmioPtr{nullptr};

    GPUContext(IOPCIDevice* pci, const ASICProfile::Hardware& profile, UInt8 rev) :
        device{pci},
        hardware{profile},
        revision{profile.initialRevision()},
        pciRevision{rev}
    {
        device->retain();
    }

    ~GPUContext()
    {
        if (rmmio) { rmmio->release(); }
        device->release();
    }

public:
    GPUContext(const GPUContext&)            = delete;
    GPUContext& operator=(const GPUContext&) = delete;

    IOPCIDevice* provider() const { return device; }
    const auto&  getASICProfile() const { return hardware; }
    const auto&  getASICRevision() const { return revision; }
    auto         getDeviceID() const { return hardware.deviceID; }
    auto         getPciRevision() const { return pciRevision; }
    auto         getDevRevision() const { return devRevision; }
    auto         getEnumRevision() const { return revision.enumerated; }
    auto         getFbOffset() const { return fbOffset; }

    bool   mapRegisters();
    UInt32 readReg32(UInt32 reg) const;
};

namespace Navi
{
    struct Targets
    {
        GPUContext* x6800{nullptr};
        GPUContext* x6810{nullptr};
        bool        exclusive{false};

        explicit operator bool() const { return x6800 || x6810; }
        bool paired() const { return x6800 && x6810; }
        GPUContext* first() const { return x6800 ? x6800 : x6810; }

        GPUContext* forProvider(const IOService* provider) const
        {
            if (x6800 && x6800->provider() == provider) { return x6800; }
            return x6810 && x6810->provider() == provider ? x6810 : nullptr;
        }

        UInt8 mask() const { return (x6800 ? 1 : 0) | (x6810 ? 2 : 0); }

        UInt8 pciMatch(const char* ids, char (&match)[22]) const;

        UInt32 videoDeviceID(UInt32 id) const
        {
            if (x6800 && x6800->getDeviceID() == id) { return 0x73BF; }
            return x6810 && x6810->getDeviceID() == id ? 0x73FF : id;
        }
    };
}

class GPURegistry
{
    GPUContext* head{nullptr};
    bool        unknownAMD{false};

public:
    GPURegistry()                              = default;
    GPURegistry(const GPURegistry&)            = delete;
    GPURegistry& operator=(const GPURegistry&) = delete;
    ~GPURegistry()
    {
        while (head) {
            auto* current = head;
            head          = current->next;
            delete current;
        }
    }

    GPUContext* find(const IOService* provider) const
    {
        for (auto* gpu = head; gpu; gpu = gpu->next) {
            if (gpu->provider() == provider) { return gpu; }
        }
        return nullptr;
    }

    void observe(IOPCIDevice* device, UInt32 vendor, UInt16 id, UInt8 revision, bool builtin)
    {
        if (!device || vendor != 0x1002 || find(device)) { return; }
        ASICProfile::Hardware hardware{};
        if (!ASICProfile::identify(id, revision, hardware) || hardware.integrated() != builtin) {
            unknownAMD = true;
            return;
        }
        auto* gpu = new GPUContext(device, hardware, revision);
        if (!gpu) {
            unknownAMD = true;
            return;
        }
        gpu->next = head;
        head      = gpu;
    }

    bool matchesDeviceTree() const;

    Navi::Targets selectNavi(UInt32 darwin, bool requested) const
    {
        if (!requested || unknownAMD || !head) { return {}; }
        Navi::Targets targets{};
        targets.exclusive = !head->next;
        if (!targets.exclusive && (darwin != 25 || head->next->next)) { return {}; }
        for (auto* gpu = head; gpu; gpu = gpu->next) {
            const auto& hw = gpu->getASICProfile();
            if (hw.integrated()) { continue; }
            if (!hw.allowsNavi(darwin, requested)) { return {}; }
            auto& slot = hw.family == ASICProfile::Family::Navi21 ? targets.x6800 : targets.x6810;
            if (slot) { return {}; }
            slot = gpu;
        }
        // Navi 22 的 X6000 芯片分类补丁也会改变另一张独显的执行路径。
        if (targets.paired() && targets.x6810->getASICProfile().family == ASICProfile::Family::Navi22) { return {}; }
        return targets;
    }

    // Vega 的全局改写仍然要求唯一的 AMD 设备。
    GPUContext* exclusive() const { return head && !head->next && !unknownAMD ? head : nullptr; }
};
