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

    // 共享映像的全局改写只能在唯一 AMD 设备已确认时安装。
    GPUContext* exclusive() const { return head && !head->next && !unknownAMD ? head : nullptr; }
};
