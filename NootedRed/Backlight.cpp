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
#include <IOKit/IODeviceTreeSupport.h>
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

bool Backlight::enabled()
{
    auto bkltArg = BaseDeviceInfo::get().modelType == WIOKit::ComputerModel::ComputerLaptop;
    PE_parse_boot_argn("AMDBacklight", &bkltArg, sizeof(bkltArg));
    return bkltArg && !checkKernelArgument("-NRedOff");
}

UInt32 Backlight::savedLevel()
{
    if (!enabled()) { return 0; }
    auto options = IORegistryEntry::fromPath("/options", gIODTPlane);
    if (options == nullptr) { return 0; }
    auto property = options->copyProperty("backlight-level");
    options->release();
    const auto data  = OSDynamicCast(OSData, property);
    UInt16     level = 0;
    if (data != nullptr && data->getLength() == sizeof(level)) {
        memcpy(&level, data->getBytesNoCopy(), sizeof(level));
    }
    OSSafeReleaseNULL(property);
    return level;
}

void Backlight::init()
{
    if (!enabled()) { return; }

    lilu.onKextLoadForce(&kextAppleBacklight);
    lilu.onKextLoadForce(&kextAppleBacklightExpert);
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
        this->bootBacklightLvl = savedLevel();
        if (this->bootBacklightLvl != 0) {
            PenguinWizardry::PatternRouteRequest boot{"__ZN35AMDRadeonX6000_AmdRadeonFramebuffer12getAttributeEjPm",
                                                       wrapGetAttribute, this->orgGetAttribute};
            SYSLOG_COND(!boot.route(patcher, id, slide, size), "Backlight", "Failed to route boot brightness query");
            patcher.clearError();
        }
    }
    else if (kextAppleBacklight.loadIndex == id) {
        PenguinWizardry::PatternRouteRequest request{"__ZN15AppleIntelPanel10setDisplayEP9IODisplay",
                                                     wrapApplePanelSetDisplay, this->orgApplePanelSetDisplay,
                                                     kApplePanelSetDisplayPattern, kApplePanelSetDisplayMask};
        if (request.route(patcher, id, slide, size, true)) {
            SYSLOG("Backlight", "Installed AppleIntelPanel::setDisplay route via %s",
                   request.resolvedByPattern ? "masked pattern" : "symbol");
            PenguinWizardry::PatternRouteRequest panelA{"__ZN16AppleIntelPanelA10setDisplayEP9IODisplay",
                                                        wrapApplePanelASetDisplay, this->orgApplePanelASetDisplay};
            SYSLOG_COND(!panelA.route(patcher, id, slide, size), "Backlight",
                        "Failed to route AppleIntelPanelA::setDisplay");
        }
        else {
            SYSLOG("Backlight", "Failed to route AppleIntelPanel::setDisplay");
        }
        patcher.clearError();
    }
    else if (kextAppleBacklightExpert.loadIndex == id) {
        PenguinWizardry::PatternRouteRequest request{
            "__ZN30AppleBacklightParameterHandler25isMCCSEnabledBuiltInPanelEj", wrapIsMCCSEnabledBuiltInPanel,
            this->orgIsMCCSEnabledBuiltInPanel};
        SYSLOG_COND(!request.route(patcher, id, slide, size), "Backlight", "Failed to route built-in panel MCCS check");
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

// 高 32 位为面板量程，零表示显示器尚未发布。低 32 位为系统请求的线性亮度。
UInt64 Backlight::currentRequest()
{
    static_assert(__atomic_always_lock_free(sizeof(UInt64), nullptr));
    return __atomic_load_n(&singleton().brightness, __ATOMIC_ACQUIRE);
}

UInt32 Backlight::scale(const UInt32 level, const UInt32 maximum, const UInt32 target)
{
    if (level == 0 || maximum == 0 || target == 0) { return 0; }
    const auto result = static_cast<UInt32>(static_cast<UInt64>(level) * target / maximum);
    return result == 0 ? 1 : result;
}

bool Backlight::setDisplayReady(const UInt32 level, const UInt32 maximum, const bool restore)
{
    if (maximum == 0 || level > maximum) { return false; }
    const auto initial  = (static_cast<UInt64>(maximum) << 32) | level;
    auto       previous = currentRequest();
    while ((previous >> 32) == 0) {
        if (__atomic_compare_exchange_n(&singleton().brightness, &previous, initial, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE))
        {
            if (restore && level != 0) { NRedECBacklight::requestUpdate(); }
            break;
        }
    }
    return true;
}

static IOService* getInternalFramebuffer(IOService* display)
{
    if (display == nullptr || display->metaCast("AppleBacklightDisplay") == nullptr) { return nullptr; }
    const auto connection  = display->getProvider();
    const auto framebuffer = connection == nullptr ? nullptr : connection->getProvider();
    if (framebuffer == nullptr || framebuffer->metaCast("AMDRadeonX6000_AmdRadeonFramebuffer") == nullptr) {
        return nullptr;
    }
    return framebuffer;
}

bool Backlight::OnAppleBacklightDisplayLoad(void* const, void* const, IOService* const newService, IONotifier* const)
{
    if (getInternalFramebuffer(newService) == nullptr) { return false; }
    const auto params = OSDynamicCast(OSDictionary, newService->getProperty("IODisplayParameters"));
    if (params == nullptr) { return false; }

    const auto linearBrightness = OSDynamicCast(OSDictionary, params->getObject("linear-brightness"));
    if (linearBrightness == nullptr) { return false; }

    const auto maxBrightness = OSDynamicCast(OSNumber, linearBrightness->getObject("max"));
    if (maxBrightness == nullptr || maxBrightness->unsigned64BitValue() > UINT32_MAX) { return false; }

    const auto current = OSDynamicCast(OSNumber, linearBrightness->getObject("value"));
    if (current != nullptr && current->unsigned64BitValue() > UINT32_MAX) { return false; }
    const auto level = current != nullptr ? current->unsigned32BitValue() : static_cast<UInt32>(currentRequest());
    return setDisplayReady(level, maxBrightness->unsigned32BitValue(),
                           current != nullptr && level == singleton().bootBacklightLvl);
}

IOReturn Backlight::wrapSetAttributeForConnection(IOService* const framebuffer, const IOIndex connectIndex,
                                                  const IOSelect attribute, const uintptr_t value)
{
    const auto original = FunctionCast(wrapSetAttributeForConnection, singleton().orgSetAttributeForConnection);
    if (attribute != kIOAppleBacklightAttribute) { return original(framebuffer, connectIndex, attribute, value); }

    auto   previous = currentRequest();
    UInt32 maximum;
    UInt32 range;
    do {
        maximum = static_cast<UInt32>(previous >> 32);
        range   = maximum == 0 ? 0xFFFFU : maximum;
        if (value > range) { return kIOReturnBadArgument; }
        if (NRedECBacklight::status() == kIOReturnIOError) { return kIOReturnIOError; }
    }
    while (!__atomic_compare_exchange_n(&singleton().brightness, &previous,
                                        (static_cast<UInt64>(maximum) << 32) | value, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE));

    // EC 尚未接管时由 AMD 即时调光。接管时工作循环读取最新请求，避免重放旧亮度。
    if (maximum != 0) {
        NRedECBacklight::requestUpdate();
        const auto status = NRedECBacklight::status();
        if (status != kIOReturnUnsupported) { return status; }
    }
    original(framebuffer, connectIndex, attribute, value);
    if (singleton().embeddedPanelLink == nullptr) { return kIOReturnNoDevice; }

    const auto level = static_cast<UInt32>(value);
    if (singleton().supportsAUX) {
        const auto auxValue = scale(level, range, singleton().maxBacklightMillinits);
        if (singleton().orgDcLinkSetBacklightLevelNits(singleton().embeddedPanelLink, true, auxValue, 50)) {
            return kIOReturnSuccess;
        }
    }
    else {
        const auto pwmValue = scale(level, range, 0xFFFF);
        if (singleton().orgDcLinkSetBacklightLevel(singleton().embeddedPanelLink, pwmValue, 0)) {
            return kIOReturnSuccess;
        }
    }

    return kIOReturnDeviceError;
}

IOReturn Backlight::wrapGetAttributeForConnection(IOService* framebuffer, IOIndex connectIndex, IOSelect attribute,
                                                  uintptr_t* value)
{
    const auto original = FunctionCast(wrapGetAttributeForConnection, singleton().orgGetAttributeForConnection);
    if (attribute != kIOAppleBacklightAttribute) { return original(framebuffer, connectIndex, attribute, value); }
    if (value == nullptr) { return kIOReturnBadArgument; }
    if (NRedECBacklight::status() == kIOReturnUnsupported) { original(framebuffer, connectIndex, attribute, value); }
    *value = static_cast<UInt32>(currentRequest());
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

// AppleBacklightExpert 只收到产品号。仅在当前线程为同一个面板执行 setDisplay 时核对显示器身份。
struct PanelBinding
{
    IOService* panel;
    IODisplay* display;
    IOService* bootFramebuffer{nullptr};
};

static ThreadLocal<PanelBinding, 4> activePanel;

IOReturn Backlight::wrapGetAttribute(IOService* framebuffer, IOSelect attribute, uintptr_t* value)
{
    const auto status = FunctionCast(wrapGetAttribute, singleton().orgGetAttribute)(framebuffer, attribute, value);
    // AppleIntelPanelA 在 bksv 缺失或为零时会先把 bklt 设为曲线最大值。
    if (attribute != 'bksv' || value == nullptr || (status == kIOReturnSuccess && *value != 0)
        || (currentRequest() >> 32) != 0)
    {
        return status;
    }
    const auto binding = activePanel.get();
    if (binding == nullptr || binding->bootFramebuffer != framebuffer) { return status; }
    *value = singleton().bootBacklightLvl;
    return kIOReturnSuccess;
}

bool Backlight::wrapApplePanelASetDisplay(IOService* self, IODisplay* display)
{
    PanelBinding binding{self, display};
    if (singleton().bootBacklightLvl != 0 && (currentRequest() >> 32) == 0) {
        binding.bootFramebuffer = getInternalFramebuffer(display);
    }
    const auto slot     = activePanel.get();
    const auto previous = slot != nullptr ? *slot : PanelBinding{};
    const auto stored   = activePanel.set(binding);
    const auto result   = FunctionCast(wrapApplePanelASetDisplay, singleton().orgApplePanelASetDisplay)(self, display);
    if (stored) {
        if (slot != nullptr) { *slot = previous; }
        else {
            activePanel.erase();
        }
    }
    return result;
}

bool Backlight::wrapIsMCCSEnabledBuiltInPanel(IOService* self, const UInt32 product)
{
    const auto mccs =
        FunctionCast(wrapIsMCCSEnabledBuiltInPanel, singleton().orgIsMCCSEnabledBuiltInPanel)(self, product);
    // 24H241 将所有 0xBxxx 产品都归为 MCCS，包括 AUO 0xB69B，导致子类在选取曲线前返回。
    if (!mccs || (product & 0xFFFFF000U) != 0xB000) { return mccs; }
    const auto binding = activePanel.get();
    if (binding == nullptr || binding->panel != self || binding->display == nullptr) { return mccs; }
    const auto display = binding->display;
    if (getInternalFramebuffer(display) == nullptr) { return mccs; }
    const auto displayProduct = OSDynamicCast(OSNumber, display->getProperty("DisplayProductID"));
    if (displayProduct == nullptr || displayProduct->unsigned32BitValue() != product) { return mccs; }
    const auto       vendor      = OSDynamicCast(OSNumber, display->getProperty("DisplayVendorID"));
    const auto       vendorId    = vendor == nullptr ? 0 : vendor->unsigned32BitValue();
    constexpr UInt32 appleVendor = 0x0610;
    if (vendorId == 0 || vendorId > 0x7FFF || vendorId == appleVendor) { return mccs; }

    SYSLOG("Backlight", "AppleIntelPanelA::setDisplay bypassed MCCS for AMD internal display %04x:%04x", vendorId,
           product);
    return false;
}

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
