// Master Logic
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <GPUContext.hpp>
#include <GPUDriversAMD/ATOMBIOS.hpp>
#include <GPUDriversAMD/CAIL/Result.hpp>
#include <GPUDriversAMD/PowerPlay.hpp>
#include <Headers/kern_patcher.hpp>
#include <IOKit/pci/IOPCIDevice.h>

class NRed
{
    GPURegistry devices;
    bool selectingGPU{false};
    GPUContext* apu{nullptr};
    Navi::Targets navi{}, video{};

    void processPatcher();

public:
    static NRed& singleton();
    static bool isRecovery();
    void         init();

    GPUContext* contextFor(const IOService* provider) const { return devices.find(provider); }
    const Navi::Targets& naviTargets() const { return navi; }
    bool        gpuSelectionPending() const { return __atomic_load_n(&selectingGPU, __ATOMIC_ACQUIRE); }
    bool        hasAPU() const { return apu != nullptr; }
    bool        ownsIGPU(const IOService* provider) const { return apu && apu->provider() == provider; }
    OSObject*   copyIGPUProperty(const char* key) const
    {
        return (apu && apu->provider() && key) ? apu->provider()->copyProperty(key) : nullptr;
    }

    // 这些接口供通过拓扑检查的 Vega 模块使用。
    const auto& getASICProfile() const { return apu->getASICProfile(); }
    const auto& getASICRevision() const { return apu->getASICRevision(); }
    UInt16      getDeviceID() const { return apu ? apu->getDeviceID() : 0; }
    auto        getPciRevision() const { return apu->getPciRevision(); }
    auto        getDevRevision() const { return apu->getDevRevision(); }
    auto        getEnumRevision() const { return apu->getEnumRevision(); }
    auto        getFbOffset() const { return apu->getFbOffset(); }

    void   hwLateInit();
    void   setProp32(const char* key, UInt32 value) const;
    UInt32 readReg32(UInt32 reg) const { return apu->readReg32(reg); }
};
