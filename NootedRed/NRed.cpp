// Master Logic
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include <AGDP.hpp>
#include <AppleGFXHDA.hpp>
#include <Backlight.hpp>
#include <DebugEnabler.hpp>
#include <DriverInjector.hpp>
#include <GPUDriversAMD/ATOMBIOS.hpp>
#include <GPUDriversAMD/CAIL/Result.hpp>
#include <GPUDriversAMD/RavenIPOffset.hpp>
#include <GPUDriversAMD/SMU.hpp>
#include <GPUDriversAMD/TTL/SWIP/SMU.hpp>
#include <HWLibs.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_devinfo.hpp>
#include <Headers/kern_iokit.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOTypes.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <KernelDisplayEvidence.hpp>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <Navi/Driver.hpp>
#include <PenguinWizardry/RuntimeMC.hpp>
#include <Regs/GC.hpp>
#include <Regs/NBIO.hpp>
#include <Regs/SMU.hpp>
#include <UMA.hpp>
#include <UserOpenGL.hpp>
#include <UserPatchCoordinator.hpp>
#include <UserProcessFilter.hpp>
#include <UserSurfaceSync.hpp>
#include <UserVideoDecode.hpp>
#include <VCN.hpp>
#include <X5000.hpp>
#include <X6000FB.hpp>
#include <kern/clock.h>
#include <libkern/OSTypes.h>
#include <libkern/c++/OSMetaClass.h>
#include <mach/i386/vm_types.h>

static NRed moduleInstance;

NRed& NRed::singleton() { return moduleInstance; }

bool NRed::isRecovery() { return (lilu.getRunMode() & LiluAPI::RunningInstallerRecovery) != 0; }

void NRed::init()
{
    SYSLOG("NRed", "|-----------------------------------------------------------------|");
    SYSLOG("NRed", "| Copyright 2022-2025 ChefKiss.                                   |");
    SYSLOG("NRed", "| If you've paid for this, you've been scammed. Ask for a refund! |");
    SYSLOG("NRed", "| Do not support tonymacx86. Support us, we truly care.           |");
    SYSLOG("NRed", "| Change the world for the better.                                |");
    SYSLOG("NRed", "|-----------------------------------------------------------------|");

    __atomic_store_n(&selectingGPU, true, __ATOMIC_RELEASE);
    Backlight::registerKexts();
    VCN::init();
    if (checkKernelArgument("-NRedVideoFix") || checkKernelArgument("-NRedNavi")) {
        lilu.onKextLoadForce(&kextRadeonX6000);
        Navi::registerKexts();
    }
    UMA::init();
    UserOpenGL::registerKext();

    lilu.onKextLoadForce(&kextRadeonX6000Framebuffer);
    lilu.onKextLoadForce(&kextRadeonX5000HWLibs);
    lilu.onKextLoadForce(&kextRadeonX5000);
    lilu.onKextLoadForce(&kextAGDP);
    lilu.onKextLoadForce(&kextAppleGFXHDA);
    if (isRecovery()) { DriverInjector::singleton().watchRecoveryPCI(); }

    lilu.onPatcherLoadForce(
        [](void* const, KernelPatcher& patcher)
        {
            singleton().processPatcher();
            __atomic_store_n(&singleton().selectingGPU, false, __ATOMIC_RELEASE);
            if (const auto& targets = singleton().naviTargets()) {
                Navi::configure(targets);
                DriverInjector::singleton().processPatcher(patcher, &targets);
                return;
            }
            if (!singleton().hasAPU()) { return; }
            Backlight::singleton().init();
            if (isRecovery()) {
                DriverInjector::singleton().processPatcher(patcher);
                return;
            }
            UserPatchCoordinator::configureDisplay(checkKernelArgument("-NRedDisplayFix"),
                                                   currentKernelVersion().major());
            UserProcessFilter::init(patcher);
            UserSurfaceSync::init(patcher);
            UserOpenGL::init(patcher);
            UserVideoDecode::init(patcher);
            UserPatchCoordinator::init(patcher);
            DriverInjector::singleton().processPatcher(patcher);
            PenguinWizardry::RuntimeMCManager::singleton().processPatcher(patcher);
        },
        nullptr);

    lilu.onKextLoadForce(
        nullptr, 0,
        [](void* const, KernelPatcher& patcher, const size_t id, const mach_vm_address_t slide, const size_t size)
        {
            if (const auto& video = singleton().video) { Navi::processVideo(video, patcher, id, slide, size); }
            if (const auto& targets = singleton().naviTargets()) {
                Navi::processKext(targets, patcher, id, slide, size);
                return;
            }
            if (!singleton().hasAPU()) { return; }
            if (!isRecovery()) { UserOpenGL::processKext(patcher, id, slide, size); }
            AGDP::singleton().processKext(patcher, id, slide, size);
            Backlight::singleton().processKext(patcher, id, slide, size);
            DebugEnabler::singleton().processKext(patcher, id, slide, size);
            X6000FB::singleton().processKext(patcher, id, slide, size);
            if (isRecovery()) { return; }
            AppleGFXHDA::singleton().processKext(patcher, id, slide, size);
            X5000HWLibs::singleton().processKext(patcher, id, slide, size);
            VCN::processKext(patcher, id, slide, size);
            X5000::singleton().processKext(patcher, id, slide, size);
            UMA::processKext(patcher, id, slide, size);
        },
        nullptr);
}

bool GPUContext::mapRegisters()
{
    if (rmmio) { return true; }
    device->setMemoryEnable(true);
    device->setBusMasterEnable(true);
    auto* map = device->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress5, kIOMapInhibitCache | kIOMapAnywhere);
    if (!map) { return false; }
    if (!map->getVirtualAddress() || map->getLength() < (PCIE_DATA2 + 1) * sizeof(UInt32)) {
        map->release();
        return false;
    }
    rmmio            = map;
    rmmioPtr         = reinterpret_cast<volatile UInt32*>(map->getVirtualAddress());
    const auto strap = hardware.integrated() ? NBIO_BASE_2 + RCC_DEV0_EPF0_STRAP0 : 0xD31U;
    devRevision = (readReg32(strap) & RCC_DEV0_EPF0_STRAP0_ATI_REV_ID_MASK) >> RCC_DEV0_EPF0_STRAP0_ATI_REV_ID_SHIFT;
    revision    = hardware.resolveRevision(devRevision, pciRevision);
    if (hardware.integrated()) {
        fbOffset = static_cast<UInt64>(readReg32(GC_BASE_0 + MC_VM_FB_OFFSET) & 0xFFFFFF) << 24;
        KernelDisplayEvidence::recordGFX9(hardware.deviceID, pciRevision, devRevision, revision.enumerated,
                                          hardware.diagnosticBits(revision), fbOffset);
        KernelDisplayEvidence::publish();
    }
    return true;
}

UInt32 GPUContext::readReg32(const UInt32 reg) const
{
    if (reg < rmmio->getLength() / sizeof(UInt32)) { return rmmioPtr[reg]; }
    rmmioPtr[PCIE_INDEX2] = reg;
    return rmmioPtr[PCIE_DATA2];
}

void NRed::hwLateInit() { PANIC_COND(!apu->mapRegisters(), "NRed", "Failed to map Vega RMMIO"); }

// DeviceInfo 每个根桥只保留一个外接显示设备。核对仍然活跃的 PCI 对象，避免误判为独占。
bool GPURegistry::matchesDeviceTree() const
{
    if (!head || unknownAMD || (head->next && head->next->next)) { return false; }
    auto* iterator = IORegistryIterator::iterateOver(gIODTPlane, kIORegistryIterateRecursively);
    if (!iterator) { return false; }
    bool complete = true;
    auto* first = head->provider();
    auto* second = head->next ? head->next->provider() : nullptr;
    while (auto* entry = iterator->getNextObject()) {
        auto* pci = OSDynamicCast(IOPCIDevice, entry);
        if (!pci || pci->isInactive()) { continue; }
        UInt32 code = 0, vendor = 0;
        const bool hasCode = WIOKit::getOSDataValue(pci, "class-code", code);
        if (hasCode && (code >> 16) != 0x03) { continue; }
        if (!WIOKit::getOSDataValue(pci, "vendor-id", vendor)) {
            if (!hasCode) { continue; }
            complete = false;
            break;
        }
        if (vendor != WIOKit::VendorID::ATIAMD) { continue; }
        if (hasCode && pci == first) { first = nullptr; }
        else if (hasCode && pci == second) { second = nullptr; }
        else {
            complete = false;
            break;
        }
    }
    complete = complete && !first && !second && iterator->isValid();
    iterator->release();
    return complete;
}

void NRed::processPatcher()
{
    auto* devInfo = DeviceInfo::create();
    if (!devInfo) {
        SYSLOG("NRed", "Device enumeration failed, skipping GPU patches");
        return;
    }
    devInfo->processSwitchOff();
    const auto observe = [this](IORegistryEntry* entry, bool builtin)
    {
        auto* pci = OSDynamicCast(IOPCIDevice, entry);
        if (!pci) { return; }
        const auto vendor = WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigVendorID);
        if (vendor != WIOKit::VendorID::ATIAMD) { return; }
        devices.observe(pci, vendor, static_cast<UInt16>(WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigDeviceID)),
                        static_cast<UInt8>(WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigRevisionID)), builtin);
    };
    observe(devInfo->videoBuiltin, true);
    for (size_t i = 0; i < devInfo->videoExternal.size(); ++i) { observe(devInfo->videoExternal[i].video, false); }
    DeviceInfo::deleter(devInfo);

    if (!devices.matchesDeviceTree()) {
        SYSLOG("NRed", "No complete AMD display inventory, skipping GPU patches");
        return;
    }
    const auto major = currentKernelVersion().major();
    navi = devices.selectNavi(major, checkKernelArgument("-NRedNavi"));
    if (major >= 23 && major <= 25 && checkKernelArgument("-NRedVideoFix") && !checkKernelArgument("-NRedNoAccel")) {
        video = devices.selectNavi(major, true);
        if (video && !navi) { return; }
    }
    if (navi) {
        if (!navi.exclusive) {
            SYSLOG("NRed", "Experimental multi-GPU mode: %s, Vega patches disabled",
                   navi.paired() ? "Navi 21 and 23" : "Navi only");
        }
        return;
    }
    auto* gpu = devices.exclusive();
    if (!gpu || !gpu->getASICProfile().integrated()) {
        SYSLOG("NRed", "No eligible AMD target, skipping shared driver patches");
        return;
    }
    apu       = gpu;
    auto* pci = apu->provider();
    if (isRecovery()) { pci->setProperty("AAPL,iokit-ignore-ndrv", kOSBooleanTrue); }
    WIOKit::renameDevice(pci, "IGPU");
    WIOKit::awaitPublishing(pci);
    UInt8 builtInBytes[] = {0x00};
    pci->setProperty("built-in", builtInBytes, sizeof(builtInBytes));
    char slotNameBytes[] = "built-in";
    pci->setProperty("AAPL,slot-name", slotNameBytes, sizeof(slotNameBytes));
    char hdaGfxBytes[] = "onboard-1";
    pci->setProperty("hda-gfx", hdaGfxBytes, sizeof(hdaGfxBytes));
}

void NRed::setProp32(const char* const key, const UInt32 value) const
{
    if (apu) { apu->provider()->setProperty(key, value, 32); }
}
