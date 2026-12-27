// AMD Display Backlight
//
// Copyright © 2024-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <GPUDriversAMD/DC/DPCD.hpp>
#include <Headers/kern_patcher.hpp>
#include <IOKit/IOService.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/graphics/IOFramebuffer.h>
#include <IOKit/graphics/IOGraphicsTypes.h>
#include <PenguinWizardry/ObjectField.hpp>

class Backlight
{
    using t_DceDriverSetBacklight       = void       (*)(void* panelCntl, UInt32 backlightPwm);
    using t_DcLinkSetBacklightLevel     = bool     (*)(void* link, UInt32 backlightPwm, UInt32 frameRamp);
    using t_DcLinkSetBacklightLevelNits = bool (*)(void* link, bool isHDR, UInt32 backlightMillinits,
                                                   UInt32 transitionTimeMs);

    ObjectField<DPCDSinkExtCaps> dcLinkCapsField;
    UInt64                       brightness{0};
    UInt64                       internalFramebufferId{0};
    UInt64                       smoothFramebufferId{0};
    UInt32                       bootBacklightLvl{0};
    // TODO: Obtain the actual max brightness for the screen
    UInt32                        maxBacklightMillinits{1000 * 512};
    IONotifier*                   dispNotif{nullptr};
    void*                         embeddedPanelLink{nullptr};
    bool                          supportsAUX{false};
    mach_vm_address_t             orgLinkCreate{0};
    t_DcLinkSetBacklightLevel     orgDcLinkSetBacklightLevel{0};
    t_DcLinkSetBacklightLevelNits orgDcLinkSetBacklightLevelNits{0};
    mach_vm_address_t             orgSetAttributeForConnection{0};
    mach_vm_address_t             orgGetAttributeForConnection{0};
    mach_vm_address_t             orgGetAttribute{0};
    mach_vm_address_t             orgSetDisplayAttributes{0};
    mach_vm_address_t             orgApplePanelSetDisplay{0};
    mach_vm_address_t             orgApplePanelASetDisplay{0};
    mach_vm_address_t             orgIsMCCSEnabledBuiltInPanel{0};

public:
    static Backlight& singleton();

    static bool   enabled(bool allowPending = false);
    static UInt64 currentRequest();
    static UInt64 smoothFramebuffer();
    static UInt32 scale(UInt32 level, UInt32 maximum, UInt32 target);

    Backlight();

    static void registerKexts();
    void init();

    void processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

private:
    static UInt32 savedLevel();
    static bool   setDisplayReady(UInt32 level, UInt32 maximum, bool restore);
    static bool   OnAppleBacklightDisplayLoad(void* target, void* refCon, IOService* newService, IONotifier* notifier);

    static bool     publishSmoothing(IOService* display, IOService* framebuffer);
    static IOReturn wrapSetDisplayAttributes(IOService* framebuffer, OSObject* attributes);
    static bool     writeAmd(UInt32 level, UInt32 transitionMs);
    static void     onRamp(OSObject* owner, IOTimerEventSource* timer);
    static void*    wrapLinkCreate(void* data);
    static IOReturn wrapSetAttributeForConnection(IOService* framebuffer, IOIndex connectIndex, IOSelect attribute,
                                                  uintptr_t value);
    static IOReturn wrapGetAttributeForConnection(IOService* framebuffer, IOIndex connectIndex, IOSelect attribute,
                                                  uintptr_t* value);
    static IOReturn wrapGetAttribute(IOService* framebuffer, IOSelect attribute, uintptr_t* value);
    static size_t   returnZero();
    static bool     wrapApplePanelSetDisplay(IOService* self, IODisplay* display);
    static bool     wrapApplePanelASetDisplay(IOService* self, IODisplay* display);
    static bool     wrapIsMCCSEnabledBuiltInPanel(IOService* self, UInt32 product);
};
