// Master Logic
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <ASICProfile.hpp>
#include <GPUDriversAMD/ATOMBIOS.hpp>
#include <GPUDriversAMD/CAIL/Result.hpp>
#include <GPUDriversAMD/PowerPlay.hpp>
#include <Headers/kern_patcher.hpp>
#include <IOKit/pci/IOPCIDevice.h>

class NRed
{
    const ASICProfile::Hardware* asic{nullptr};
    ASICProfile::Revision        asicRevision{};
    IOPCIDevice*                 iGPU{nullptr};        // TODO: Remove!
    IOMemoryMap*                 rmmio{nullptr};       // TODO: Remove!
    volatile UInt32*             rmmioPtr{nullptr};    // TODO: Remove!
    UInt16                       deviceID{0};          // TODO: Remove!
    UInt8                        pciRevision{0};       // TODO: Remove!
    UInt16                       devRevision{0};       // TODO: Remove!
    UInt64                       fbOffset{0};          // TODO: Remove!

public:
    static NRed& singleton();

    const ASICProfile::Hardware& getASICProfile() const { return *asic; }
    const ASICProfile::Revision& getASICRevision() const { return asicRevision; }
    bool ownsIGPU(const IOService* provider) const { return provider && provider == iGPU; }
    OSObject* copyIGPUProperty(const char* key) const { return (iGPU && key) ? iGPU->copyProperty(key) : nullptr; }
    auto getDeviceID() const { return deviceID; }              // TODO: Remove!
    auto getPciRevision() const { return pciRevision; }        // TODO: Remove!
    auto getDevRevision() const { return devRevision; }        // TODO: Remove!
    auto getEnumRevision() const { return asicRevision.enumerated; }      // TODO: Remove!
    auto getFbOffset() const { return fbOffset; }              // TODO: Remove!

    void init();
    void hwLateInit();        // TODO: Remove!
    void processPatcher();    // TODO: Remove!

    void   setProp32(const char* key, UInt32 value) const;    // TODO: Remove!
    UInt32 readReg32(UInt32 reg) const;                       // TODO: Remove!
};
