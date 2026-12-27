// External Audio Patches
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include <AppleGFXHDA.hpp>
#include <AudioController.hpp>
#include <DisplayAudio.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_iokit.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <libkern/OSTypes.h>

static constexpr UInt32 AMDVendorID        = 0x1002;
static constexpr UInt32 RavenHDMIDeviceID  = AudioController::Raven;
static constexpr UInt32 RenoirHDMIDeviceID = AudioController::Renoir;

static AppleGFXHDA moduleInstance;

AppleGFXHDA& AppleGFXHDA::singleton() { return moduleInstance; }

void AppleGFXHDA::processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
{
    if (kextAppleGFXHDA.loadIndex != id) { return; }

    NRed::singleton().hwLateInit();

    const auto major = currentKernelVersion().major();
    auto& red = NRed::singleton();
    red.setProp32("NRedAudioNativeProfiles", 0);
    if (major > 25 || (major >= 23 && !checkKernelArgument("-NRedNoAudioFix"))) {
        if (major > 25 || !AudioController::install({patcher, id, {slide, size}})) {
            // 未识别的新驱动不回退到旧版控制器的固定成员布局。
            red.setProp32("NRedAudioNativeProfiles", ~UInt32{0});
            return;
        }
        nativeProfiles = true;
        KernelPatcher::RouteRequest probe{AudioController::Probe, wrapProbe, orgProbe};
        const bool ready = patcher.routeMultipleLong(id, &probe, 1, slide, size);
        if (!ready) { patcher.clearError(); }
        red.setProp32("NRedAudioNativeProfiles", ready ? 1 : 2);
        if (ready && major == 24 && red.getDeviceID() == 0x1636 && red.getPciRevision() == 0xD8
            && lilu.getRunMode() == LiluAPI::RunningNormal && !checkKernelArgument("-NRedNoHDMIWakeFix")) {
            red.setProp32("NRedHDMIWakeAudio", HDMIWake::installAudio({patcher, id, {slide, size}}));
        }
        return;
    }

    KernelPatcher::SolveRequest solveRequests[] = {
        {"__ZN34AppleGFXHDAFunctionGroupATI_Tahiti10gMetaClassE", this->orgFunctionGroupTahiti},
        {"__ZN26AppleGFXHDAWidget_1002AAA010gMetaClassE", this->orgWidget1002AAA0},
    };
    PANIC_COND(!patcher.solveMultiple(id, solveRequests, slide, size, true), "AGFXHDA", "Failed to solve symbols");

    KernelPatcher::RouteRequest requests[] = {
        {"__ZN21AppleGFXHDAController5probeEP9IOServicePi", wrapProbe, this->orgProbe},
        {"__ZN31AppleGFXHDAFunctionGroupFactory27createAppleHDAFunctionGroupEP11DevIdStruct",
         wrapCreateAppleHDAFunctionGroup, this->orgCreateAppleHDAFunctionGroup},
        {"__ZN24AppleGFXHDAWidgetFactory20createAppleHDAWidgetEP11DevIdStruct", wrapCreateAppleHDAWidget,
         this->orgCreateAppleHDAWidget},
    };
    PANIC_COND(!patcher.routeMultipleLong(id, requests, slide, size), "AGFXHDA", "Failed to route symbols");
}

IOService* AppleGFXHDA::wrapProbe(IOService* that, IOService* provider, SInt32* score)
{
    const auto dev = OSDynamicCast(IOPCIDevice, provider);
    if (!that || !score || dev == nullptr) { return FunctionCast(wrapProbe, singleton().orgProbe)(that, provider, score); }

    const auto vendorID = WIOKit::readPCIConfigValue(dev, WIOKit::kIOPCIConfigVendorID);
    const auto deviceID = WIOKit::readPCIConfigValue(dev, WIOKit::kIOPCIConfigDeviceID);
    if (vendorID != AMDVendorID || (deviceID != RavenHDMIDeviceID && deviceID != RenoirHDMIDeviceID)) {
        DBGLOG("GFXHDA", "Device is not Raven or Renoir, calling org.");
        return FunctionCast(wrapProbe, singleton().orgProbe)(that, provider, score);
    }

    provider->setName("HDAU");

    UInt8 bytes[] = {0x00};
    dev->setProperty("built-in", bytes, sizeof(bytes));

    that->setProperty("NootedRedGFXHDA", bytes, sizeof(bytes));

    char hdaGfxBytes[] = "onboard-1";
    dev->setProperty("hda-gfx", hdaGfxBytes, sizeof(hdaGfxBytes));

    if (singleton().nativeProfiles) { return FunctionCast(wrapProbe, singleton().orgProbe)(that, provider, score); }

    singleton().controller.provider(that)                   = provider;
    singleton().controller.vendorID(that)                   = vendorID;
    singleton().controller.deviceID(that)                   = deviceID;
    singleton().controller.integratedCodecAddressMask(that) = 0x1;
    singleton().controller.codecAddressMask(that)           = 0x1;
    singleton().controller.useRirb(that)                    = true;
    singleton().controller.timeIntervalFilterOrder(that)    = 9;
    singleton().controller.intIndex(that)                   = 1;
    singleton().controller.inputSampleLatency(that)         = 1;
    singleton().controller.outputSampleLatency(that)        = 1;
    singleton().controller.inputSafetyOffset(that)          = 0x28;
    singleton().controller.outputSafetyOffset(that)         = 0x28;
    singleton().controller.inputSafetyOffsetLowPower(that)  = 0x28;
    singleton().controller.outputSafetyOffsetLowPower(that) = 0x28;
    singleton().controller.inputEntrySize(that)             = 0x3000;
    singleton().controller.outputEntrySize(that)            = 0x3000;
    singleton().controller.regAccessReady(that)             = true;

    *score = 1;

    DBGLOG("GFXHDA", "Initialised Raven or Renoir device.");

    return that;
}

void* AppleGFXHDA::wrapCreateAppleHDAFunctionGroup(void* devId)
{
    if (!devId) { return FunctionCast(wrapCreateAppleHDAFunctionGroup, singleton().orgCreateAppleHDAFunctionGroup)(devId); }
    const auto vendorID = getMember<UInt16>(devId, 0x2);
    const auto deviceID = getMember<UInt32>(devId, 0x8);
    if (vendorID == AMDVendorID && (deviceID == RavenHDMIDeviceID || deviceID == RenoirHDMIDeviceID)) {
        return singleton().orgFunctionGroupTahiti->alloc();
    }
    return FunctionCast(wrapCreateAppleHDAFunctionGroup, singleton().orgCreateAppleHDAFunctionGroup)(devId);
}

void* AppleGFXHDA::wrapCreateAppleHDAWidget(void* devId)
{
    if (!devId) { return FunctionCast(wrapCreateAppleHDAWidget, singleton().orgCreateAppleHDAWidget)(devId); }
    auto vendorID = getMember<UInt16>(devId, 0x2);
    auto deviceID = getMember<UInt32>(devId, 0x8);
    if (vendorID == AMDVendorID && (deviceID == RavenHDMIDeviceID || deviceID == RenoirHDMIDeviceID)) {
        return singleton().orgWidget1002AAA0->alloc();
    }
    return FunctionCast(wrapCreateAppleHDAWidget, singleton().orgCreateAppleHDAWidget)(devId);
}
