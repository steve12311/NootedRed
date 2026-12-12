// AMD Display Backlight
// TODO: Get rid of this absolute garbage.
//
// Copyright © 2024-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include <Backlight.hpp>
#include <ECBacklight.hpp>
#include <GPUDriversAMD/DC/SignalTypes.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_devinfo.hpp>
#include <Headers/kern_iokit.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IONotifier.h>
#include <IOKit/IOReturn.h>
#include <IOKit/IOService.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/graphics/IODisplay.h>
#include <IOKit/graphics/IOFramebuffer.h>
#include <IOKit/graphics/IOGraphicsTypes.h>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <PenguinWizardry/PatcherPlus.hpp>
#include <libkern/OSTypes.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSNumber.h>
#include <mach/i386/vm_types.h>
#include <pexpert/pexpert.h>

static const UInt8 kLinkCreatePattern[]     = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                               0x53, 0x48, 0x81, 0xEC, 0x00, 0x03, 0x00, 0x00, 0x49, 0x89, 0xFD, 0x48,
                                               0x8B, 0x05, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x00, 0x48, 0x00, 0x00,
                                               0x00, 0xBF, 0x00, 0x00, 0x00, 0x00, 0xE8, 0x00, 0x00, 0x00, 0x00};
static const UInt8 kLinkCreatePatternMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                               0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
                                               0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x00,
                                               0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00};

static const UInt8 kDcLinkSetBacklightLevelPattern[]     = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55,
                                                            0x41, 0x54, 0x53, 0x50, 0x41, 0x89, 0xD6, 0x41, 0x89, 0xF4};
static const UInt8 kDcLinkSetBacklightLevelPattern1404[] = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56,
                                                            0x41, 0x55, 0x41, 0x54, 0x53, 0x50, 0x89, 0xD3,
                                                            0x41, 0x89, 0xF6, 0x49, 0x89, 0xFC};

static const UInt8 kDcLinkSetBacklightLevelNitsPattern[]     = {0x55, 0x48, 0x89, 0xE5, 0x53, 0x50, 0x40, 0x88,
                                                                0x75, 0x00, 0x48, 0x85, 0xFF, 0x74, 0x00};
static const UInt8 kDcLinkSetBacklightLevelNitsPatternMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                                0xFF, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};

// Sonoma 使用 r12 保存 display，Sequoia 和 Tahoe 使用 r15。掩码也忽略栈保护值的 RIP 相对位移。
static const UInt8 kApplePanelSetDisplayPattern[] = {
    0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83,
    0xEC, 0x78, 0x49, 0x89, 0xF4, 0x48, 0x89, 0xFB, 0x48, 0x8B, 0x05, 0x00, 0x00, 0x00, 0x00,
    0x48, 0x8B, 0x00, 0x48, 0x89, 0x45, 0xD0,
};
static const UInt8 kApplePanelSetDisplayMask[] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
};

static constexpr UInt32 kIOAppleBacklightAttribute = 'bklt';

static Backlight moduleInstance;

Backlight& Backlight::singleton() { return moduleInstance; }

Backlight::Backlight()
{
    if (currentKernelVersion() <= MACOS_10_15_X) { this->dcLinkCapsField = 0x1EA; }
    else if (currentKernelVersion().majorMatches(MACOS_11)) {
        this->dcLinkCapsField = 0x26C;
    }
    else if (currentKernelVersion().majorMatches(MACOS_12)) {
        this->dcLinkCapsField = 0x284;
    }
    else {
        this->dcLinkCapsField = 0x28C;
    }
}

void Backlight::init()
{
    auto bkltArg = BaseDeviceInfo::get().modelType == WIOKit::ComputerModel::ComputerLaptop;
    PE_parse_boot_argn("AMDBacklight", &bkltArg, sizeof(bkltArg));
    if (!bkltArg) { return; }

    lilu.onKextLoadForce(&kextAppleBacklight);
    lilu.onKextLoadForce(&kextAppleMCCSControl);

    auto matching = IOService::serviceMatching("AppleBacklightDisplay");
    if (matching == nullptr) {
        SYSLOG("Backlight", "Failed to create match dictionary");
        return;
    }

    this->dispNotif =
        IOService::addMatchingNotification(gIOFirstMatchNotification, matching, OnAppleBacklightDisplayLoad, nullptr);
    SYSLOG_COND(this->dispNotif == nullptr, "Backlight", "Failed to register notification");
    OSSafeReleaseNULL(matching);
}

void Backlight::processKext(KernelPatcher& patcher, const size_t id, const mach_vm_address_t slide, const size_t size)
{
    if (kextRadeonX6000Framebuffer.loadIndex == id) {
        if (currentKernelVersion() >= MACOS_14_4) {
            PenguinWizardry::PatternSolveRequest solveRequest{
                "_dc_link_set_backlight_level", this->orgDcLinkSetBacklightLevel, kDcLinkSetBacklightLevelPattern1404};
            PANIC_COND(!solveRequest.solve(patcher, id, slide, size), "Backlight",
                       "Failed to resolve dc_link_set_backlight_level");
        }
        else {
            PenguinWizardry::PatternSolveRequest solveRequest{
                "_dc_link_set_backlight_level", this->orgDcLinkSetBacklightLevel, kDcLinkSetBacklightLevelPattern};
            PANIC_COND(!solveRequest.solve(patcher, id, slide, size), "Backlight",
                       "Failed to resolve dc_link_set_backlight_level");
        }

        PenguinWizardry::PatternSolveRequest solveRequest{
            "_dc_link_set_backlight_level_nits", this->orgDcLinkSetBacklightLevelNits,
            kDcLinkSetBacklightLevelNitsPattern, kDcLinkSetBacklightLevelNitsPatternMask};
        PANIC_COND(!solveRequest.solve(patcher, id, slide, size), "Backlight",
                   "Failed to resolve dc_link_set_backlight_level_nits");
        PenguinWizardry::PatternRouteRequest requests[] = {
            {"_link_create", wrapLinkCreate, this->orgLinkCreate, kLinkCreatePattern, kLinkCreatePatternMask},
            {"__ZN35AMDRadeonX6000_AmdRadeonFramebuffer25setAttributeForConnectionEijm", wrapSetAttributeForConnection,
             this->orgSetAttributeForConnection},
            {"__ZN35AMDRadeonX6000_AmdRadeonFramebuffer25getAttributeForConnectionEijPm", wrapGetAttributeForConnection,
             this->orgGetAttributeForConnection},
        };
        PANIC_COND(!PenguinWizardry::PatternRouteRequest::routeAll(patcher, id, requests, slide, size), "Backlight",
                   "Failed to route backlight symbols");
    }
    else if (kextAppleBacklight.loadIndex == id) {
        PenguinWizardry::PatternRouteRequest request{"__ZN15AppleIntelPanel10setDisplayEP9IODisplay",
                                                     wrapApplePanelSetDisplay, this->orgApplePanelSetDisplay,
                                                     kApplePanelSetDisplayPattern, kApplePanelSetDisplayMask};
        if (request.route(patcher, id, slide, size, true)) {
            SYSLOG("Backlight", "Installed AppleIntelPanel::setDisplay route via %s",
                   request.resolvedByPattern ? "masked pattern" : "symbol");
        }
        else {
            SYSLOG("Backlight", "Failed to route AppleIntelPanel::setDisplay");
        }
        patcher.clearError();
    }
    else if (kextAppleMCCSControl.loadIndex == id) {
        KernelPatcher::RouteRequest requests[] = {
            {"__ZN25AppleMCCSControlGibraltar5probeEP9IOServicePi", returnZero},
            {"__ZN21AppleMCCSControlCello5probeEP9IOServicePi", returnZero},
        };
        patcher.routeMultiple(id, requests, slide, size);
        patcher.clearError();
    }
}

bool Backlight::OnAppleBacklightDisplayLoad(void* const, void* const, IOService* const newService, IONotifier* const)
{
    const auto params = OSDynamicCast(OSDictionary, newService->getProperty("IODisplayParameters"));
    if (params == nullptr) { return false; }

    const auto linearBrightness = OSDynamicCast(OSDictionary, params->getObject("linear-brightness"));
    if (linearBrightness == nullptr) { return false; }

    const auto maxBrightness = OSDynamicCast(OSNumber, linearBrightness->getObject("max"));
    if (maxBrightness == nullptr) { return false; }

    if (maxBrightness->unsigned32BitValue() == 0) { return false; }

    __atomic_store_n(&singleton().maxBacklightLvl, maxBrightness->unsigned32BitValue(), __ATOMIC_RELEASE);
    const auto current = OSDynamicCast(OSNumber, linearBrightness->getObject("value"));
    if (current != nullptr) {
        __atomic_store_n(&singleton().curBacklightLvl, current->unsigned32BitValue(), __ATOMIC_RELEASE);
    }
    NRedECBacklight::setDisplayReady(__atomic_load_n(&singleton().curBacklightLvl, __ATOMIC_ACQUIRE),
                                     maxBrightness->unsigned32BitValue());

    return true;
}

IOReturn Backlight::wrapSetAttributeForConnection(IOService* const framebuffer, const IOIndex connectIndex,
                                                  const IOSelect attribute, const uintptr_t value)
{
    if (attribute == kIOAppleBacklightAttribute && NRedECBacklight::hasBackend()) {
        if (value > 0xFFFFFFFF) { return kIOReturnBadArgument; }
        const auto status = NRedECBacklight::queue(static_cast<UInt32>(value),
                                                   __atomic_load_n(&singleton().maxBacklightLvl, __ATOMIC_ACQUIRE));
        if (status == kIOReturnSuccess) {
            __atomic_store_n(&singleton().curBacklightLvl, static_cast<UInt32>(value), __ATOMIC_RELEASE);
            return status;
        }
        if (status != kIOReturnUnsupported) { return status; }
    }
    const auto ret = FunctionCast(wrapSetAttributeForConnection, singleton().orgSetAttributeForConnection)(
        framebuffer, connectIndex, attribute, value);
    if (attribute != kIOAppleBacklightAttribute) { return ret; }

    const auto current = static_cast<UInt32>(value);
    __atomic_store_n(&singleton().curBacklightLvl, current, __ATOMIC_RELEASE);

    if (singleton().embeddedPanelLink == nullptr) { return kIOReturnNoDevice; }

    const auto maximum = __atomic_load_n(&singleton().maxBacklightLvl, __ATOMIC_ACQUIRE);
    if (maximum == 0) { return kIOReturnInternalError; }

    const auto percentage = current * 100 / maximum;

    if (singleton().supportsAUX) {
        const auto auxValue = (singleton().maxBacklightMillinits * percentage) / 100;
        if (singleton().orgDcLinkSetBacklightLevelNits(singleton().embeddedPanelLink, true, auxValue, 50)) {
            return kIOReturnSuccess;
        }
    }
    else {
        const auto pwmValue = (percentage * 0xFFFF) / 100;
        if (singleton().orgDcLinkSetBacklightLevel(singleton().embeddedPanelLink, pwmValue, 0)) {
            return kIOReturnSuccess;
        }
    }

    return kIOReturnDeviceError;
}

IOReturn Backlight::wrapGetAttributeForConnection(IOService* framebuffer, IOIndex connectIndex, IOSelect attribute,
                                                  uintptr_t* value)
{
    if (attribute == kIOAppleBacklightAttribute && NRedECBacklight::hasBackend()) {
        if (value == nullptr) { return kIOReturnBadArgument; }
        *value = NRedECBacklight::currentLevel();
        return kIOReturnSuccess;
    }
    const auto ret = FunctionCast(wrapGetAttributeForConnection, singleton().orgGetAttributeForConnection)(
        framebuffer, connectIndex, attribute, value);
    if (attribute != kIOAppleBacklightAttribute) { return ret; }
    *value = __atomic_load_n(&singleton().curBacklightLvl, __ATOMIC_ACQUIRE);
    return kIOReturnSuccess;
}

void* Backlight::wrapLinkCreate(void* data)
{
    const auto ret = FunctionCast(wrapLinkCreate, singleton().orgLinkCreate)(data);
    if (ret == nullptr) { return ret; }

    const auto signalType = getMember<UInt32>(ret, 0x38);
    switch (signalType) {
        case SIGNAL_TYPE_LVDS: {
            if (singleton().embeddedPanelLink == nullptr) { singleton().embeddedPanelLink = ret; }
            else {
                SYSLOG("Backlight", "Found multiple embedded panel links. This may be a bug. Please report this.");
            }
        } break;
        case SIGNAL_TYPE_EDP: {
            if (singleton().embeddedPanelLink == nullptr) {
                singleton().embeddedPanelLink = ret;
                const auto& linkCaps          = singleton().dcLinkCapsField(ret);
                // TODO: PWM should be used for SDR mode on LCD HDR panels,
                // but AUX for HDR mode. Linux doesn't support HDR properly,
                // but macOS does, so here's another thing to fix.
                singleton().supportsAUX = linkCaps.oled != 0;
            }
            else {
                SYSLOG("Backlight", "Found multiple embedded panel links. This may be a bug. Please report this.");
            }
        } break;
        default: break;
    }

    return ret;
}

struct ApplePanelData
{
    UInt32 uid;
    UInt8  deviceData[36];
};

static ApplePanelData appleBacklightData[] = {
    {14,
     {0x00, 0x11, 0x00, 0x00, 0x00, 0x34, 0x00, 0x52, 0x00, 0x73, 0x00, 0x94, 0x00, 0xBE, 0x00, 0xFA, 0x01, 0x36,
      0x01, 0x72, 0x01, 0xC5, 0x02, 0x2F, 0x02, 0xB9, 0x03, 0x60, 0x04, 0x1A, 0x05, 0x0A, 0x06, 0x0E, 0x07, 0x10}},
    {15,
     {0x00, 0x11, 0x00, 0x00, 0x00, 0x36, 0x00, 0x54, 0x00, 0x7D, 0x00, 0xB2, 0x00, 0xF5, 0x01, 0x49, 0x01, 0xB1,
      0x02, 0x2B, 0x02, 0xB8, 0x03, 0x59, 0x04, 0x13, 0x04, 0xEC, 0x05, 0xF3, 0x07, 0x34, 0x08, 0xAF, 0x0A, 0xD9}},
    {16,
     {0x00, 0x11, 0x00, 0x00, 0x00, 0x18, 0x00, 0x27, 0x00, 0x3A, 0x00, 0x52, 0x00, 0x71, 0x00, 0x96, 0x00, 0xC4,
      0x00, 0xFC, 0x01, 0x40, 0x01, 0x93, 0x01, 0xF6, 0x02, 0x6E, 0x02, 0xFE, 0x03, 0xAA, 0x04, 0x78, 0x05, 0x6C}},
    {17,
     {0x00, 0x11, 0x00, 0x00, 0x00, 0x1F, 0x00, 0x34, 0x00, 0x4F, 0x00, 0x71, 0x00, 0x9B, 0x00, 0xCF, 0x01, 0x0E,
      0x01, 0x5D, 0x01, 0xBB, 0x02, 0x2F, 0x02, 0xB9, 0x03, 0x60, 0x04, 0x29, 0x05, 0x1E, 0x06, 0x44, 0x07, 0xA1}},
    {18,
     {0x00, 0x11, 0x00, 0x00, 0x00, 0x53, 0x00, 0x8C, 0x00, 0xD5, 0x01, 0x31, 0x01, 0xA2, 0x02, 0x2E, 0x02, 0xD8,
      0x03, 0xAE, 0x04, 0xAC, 0x05, 0xE5, 0x07, 0x59, 0x09, 0x1C, 0x0B, 0x3B, 0x0D, 0xD0, 0x10, 0xEA, 0x14, 0x99}},
    {19,
     {0x00, 0x11, 0x00, 0x00, 0x02, 0x8F, 0x03, 0x53, 0x04, 0x5A, 0x05, 0xA1, 0x07, 0xAE, 0x0A, 0x3D, 0x0E, 0x14,
      0x13, 0x74, 0x1A, 0x5E, 0x24, 0x18, 0x31, 0xA9, 0x44, 0x59, 0x5E, 0x76, 0x83, 0x11, 0xB6, 0xC7, 0xFF, 0x7B}},
    {24,
     {0x00, 0x11, 0x00, 0x01, 0x00, 0x34, 0x00, 0x52, 0x00, 0x73, 0x00, 0x94, 0x00, 0xBE, 0x00, 0xFA, 0x01, 0x36,
      0x01, 0x72, 0x01, 0xC5, 0x02, 0x2F, 0x02, 0xB9, 0x03, 0x60, 0x04, 0x1A, 0x05, 0x0A, 0x06, 0x0E, 0x07, 0x10}},
};

size_t Backlight::returnZero() { return 0; }

static OSCollection* copyApplePanelsWithCurve(IOService* panel, OSDictionary* panels, const UInt32 uid,
                                              const UInt32 product)
{
    for (const auto& entry : appleBacklightData) {
        if (entry.uid != uid) { continue; }

        char key[24];
        snprintf(key, sizeof(key), "F%uT%04x", uid, product);
        if (OSDynamicCast(OSData, panels->getObject(key)) != nullptr) { return nullptr; }

        auto copy = panels->copyCollection();
        const auto dictionary = OSDynamicCast(OSDictionary, copy);
        auto curve = OSData::withBytes(entry.deviceData, sizeof(entry.deviceData));
        const auto installed = dictionary != nullptr && curve != nullptr && dictionary->setObject(key, curve)
            && panel->setProperty("ApplePanels", dictionary);
        OSSafeReleaseNULL(curve);
        if (installed) {
            DBGLOG("Backlight", "Installed ApplePanels curve %s", key);
            return copy;
        }
        SYSLOG("Backlight", "Failed to install ApplePanels curve %s", key);
        OSSafeReleaseNULL(copy);
        break;
    }
    return nullptr;
}

bool Backlight::wrapApplePanelSetDisplay(IOService* self, IODisplay* display)
{
    static bool loggedFirstCall = false;
    const auto firstCall = !__atomic_exchange_n(&loggedFirstCall, true, __ATOMIC_RELAXED);
    auto panels = self->copyProperty("ApplePanels");
    if (panels == nullptr) { panels = self->copyProperty("ApplePanel"); }
    auto* const dictionary = OSDynamicCast(OSDictionary, panels);
    const auto* const product =
        display == nullptr ? nullptr : OSDynamicCast(OSNumber, display->getProperty("DisplayProductID"));
    const auto hasPanelData = dictionary != nullptr && product != nullptr;
    UInt32 uid = 0;
    IOReturn uidStatus = kIOReturnNoDevice;
    if (firstCall || hasPanelData) {
        const auto provider = OSDynamicCast(IOACPIPlatformDevice, self->getProvider());
        if (provider != nullptr) { uidStatus = provider->evaluateInteger("_UID", &uid); }
    }
    if (firstCall) {
        SYSLOG("Backlight", "AppleIntelPanel::setDisplay first call: PNLF _UID=%u uidStatus=0x%x productPresent=%d "
                           "panelDictionaryPresent=%d",
               uid, static_cast<unsigned>(uidStatus), product != nullptr, dictionary != nullptr);
    }
    auto replacement = hasPanelData && uidStatus == kIOReturnSuccess
        ? copyApplePanelsWithCurve(self, dictionary, uid, product->unsigned32BitValue())
        : nullptr;
    const auto result = FunctionCast(wrapApplePanelSetDisplay, singleton().orgApplePanelSetDisplay)(self, display);
    // Apple 在把选中的曲线存入 ApplePanel 之前会移除 ApplePanels。
    OSSafeReleaseNULL(replacement);
    OSSafeReleaseNULL(panels);
    DBGLOG("Backlight", "AppleIntelPanel::setDisplay result: %d", result);
    return result;
}
