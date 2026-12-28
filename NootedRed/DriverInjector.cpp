// IOKit Personality Injector
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include <DriverInjector.hpp>
#include <GPUContext.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <kern/thread_call.h>
#include <libkern/OSTypes.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSObject.h>
#include <libkern/c++/OSString.h>

static DriverInjector moduleInstance;

static const char* pathPCIFamily = "/System/Library/Extensions/IOPCIFamily.kext/Contents/MacOS/IOPCIFamily";
static KernelPatcher::KextInfo kextPCIFamily{
    "com.apple.iokit.IOPCIFamily", &pathPCIFamily, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};
static thread_call_t recoveryMatch;

static const char com_apple_kext_AMDRadeonX5000[] = {
#embed "Personalities/com.apple.kext.AMDRadeonX5000.xml" suffix(, '\0')
};
static const char com_apple_kext_AMDRadeonX5000HWServices[] = {
#embed "Personalities/com.apple.kext.AMDRadeonX5000HWServices.xml" suffix(, '\0')
};
static const char com_apple_kext_AMDRadeonX6000Framebuffer[] = {
#embed "Personalities/com.apple.kext.AMDRadeonX6000Framebuffer.xml" suffix(, '\0')
};
static const char com_apple_driver_AppleGFXHDA[] = {
#embed "Personalities/com.apple.driver.AppleGFXHDA.xml" suffix(, '\0')
};

static const char naviFramebuffer[] = {
#embed "Personalities/Navi/com.apple.kext.AMDRadeonX6000Framebuffer.xml" suffix(, '\0')
};
static const char naviFramebuffer11[] = {
#embed "Personalities/Navi/com.apple.kext.AMDRadeonX6000Framebuffer_BigSur.xml" suffix(, '\0')
};
static const char naviAccelerator[] = {
#embed "Personalities/Navi/com.apple.kext.AMDRadeonX6000.xml" suffix(, '\0')
};
static const char naviServices[] = {
#embed "Personalities/Navi/com.apple.kext.AMDRadeonX6000HWServices.xml" suffix(, '\0')
};

DriverInjector::DriverInjector() :
    vegaDrivers{
        Driver("com.apple.kext.AMDRadeonX6000Framebuffer", com_apple_kext_AMDRadeonX6000Framebuffer),
        Driver("com.apple.driver.AppleGFXHDA", com_apple_driver_AppleGFXHDA),
        Driver("com.apple.kext.AMDRadeonX5000", com_apple_kext_AMDRadeonX5000),
        Driver("com.apple.kext.AMDRadeonX5000HWServices", com_apple_kext_AMDRadeonX5000HWServices),
    },
    naviDrivers{
        Driver("com.apple.kext.AMDRadeonX6000Framebuffer",
               currentKernelVersion().majorMatches(MACOS_11) ? naviFramebuffer11 : naviFramebuffer,
               currentKernelVersion().majorMatches(MACOS_11) ? sizeof(naviFramebuffer11) : sizeof(naviFramebuffer)),
        Driver("com.apple.kext.AMDRadeonX6000", naviAccelerator),
        Driver("com.apple.kext.AMDRadeonX6000HWServices", naviServices),
    }
{ }

DriverInjector& DriverInjector::singleton() { return moduleInstance; }

void DriverInjector::watchRecoveryPCI()
{
    lilu.onKextLoadForce(&kextPCIFamily, 1, [](void*, KernelPatcher&, size_t id, mach_vm_address_t, size_t) {
        if (id != kextPCIFamily.loadIndex) { return; }
        // 匹配可能加载 X6000，需在 IOPCIFamily 加载回调之外执行。
        auto call = __atomic_exchange_n(&recoveryMatch, nullptr, __ATOMIC_ACQ_REL);
        if (call) { thread_call_enter1(call, call); }
    });
}

UInt8 Navi::Targets::pciMatch(const char* ids, char (&match)[22]) const
{
    match[0] = 0;
    if (!ids) { return 0; }
    UInt8 result = 0;
    const auto add = [&](const GPUContext* gpu, UInt8 bit)
    {
        if (!gpu) { return; }
        char id[11];
        snprintf(id, sizeof(id), "0x%04X1002", gpu->getDeviceID());
        const auto* token = strstr(ids, id);
        if (!token || (token != ids && token[-1] != ' ') || (token[10] && token[10] != ' ')) { return; }
        if (result) { match[10] = ' '; }
        memcpy(match + (result ? 11 : 0), id, sizeof(id));
        result |= bit;
    };
    add(x6800, 1);
    add(x6810, 2);
    return result;
}

void DriverInjector::processPatcher(KernelPatcher& patcher, const Navi::Targets* navi)
{
    const bool noAccel = checkKernelArgument("-NRedNoAccel");
    const bool recovery = !navi && NRed::isRecovery();
    drivers            = navi ? naviDrivers : vegaDrivers;
    driverCount        = navi ? (noAccel ? 1 : arrsize(naviDrivers))
                              : (recovery ? 1 : (noAccel ? 2 : arrsize(vegaDrivers)));
    constexpr auto addDrivers = "__ZN11IOCatalogue10addDriversEP7OSArrayb";
    if (recovery) {
        auto catalogue = reinterpret_cast<void**>(patcher.solveSymbol(KernelPatcher::KernelID, "_gIOCatalogue"));
        patcher.clearError();
        orgAddDrivers = patcher.solveSymbol(KernelPatcher::KernelID, addDrivers);
        patcher.clearError();
        if (catalogue && *catalogue && orgAddDrivers) {
            auto call = thread_call_allocate([](void* context, void* handle) {
                auto& injector = singleton();
                auto* personalities = OSArray::withArray(injector.vegaDrivers[0].personalities);
                const bool added = personalities && FunctionCast(wrapAddDrivers, injector.orgAddDrivers)(
                    context, personalities, true);
                OSSafeReleaseNULL(personalities);
                SYSLOG_COND(!added, "DriverInjector", "Failed to match the Recovery framebuffer");
                thread_call_free(static_cast<thread_call_t>(handle));
            }, *catalogue);
            if (call) {
                __atomic_store_n(&recoveryMatch, call, __ATOMIC_RELEASE);
                return;
            }
        }
    }
    if (navi) {
        for (size_t i = 0; i < driverCount; ++i) {
            auto* list = drivers[i].personalities;
            UInt8 covered = 0;
            for (auto index = list->getCount(); index > 0; --index) {
                auto* dict = OSDynamicCast(OSDictionary, list->getObject(index - 1));
                auto* ids  = dict ? OSDynamicCast(OSString, dict->getObject("IOPCIMatch")) : nullptr;
                char match[22]{};
                const auto mask = navi->pciMatch(ids ? ids->getCStringNoCopy() : nullptr, match);
                if (!mask) {
                    list->removeObject(index - 1);
                    continue;
                }
                auto* exact = OSString::withCString(match);
                if (!exact) { return; }
                const bool ok = dict->setObject("IOPCIMatch", exact);
                exact->release();
                if (!ok) { return; }
                covered |= mask;
            }
            if (covered != navi->mask()) {
                SYSLOG("DriverInjector", "Incomplete Navi match for %s", drivers[i].identifier);
                return;
            }
        }
    }
    KernelPatcher::RouteRequest request{addDrivers, wrapAddDrivers, this->orgAddDrivers};
    PANIC_COND(!patcher.routeMultipleLong(KernelPatcher::KernelID, &request, 1), "DriverInjector",
               "Failed to route addDrivers");
}

bool DriverInjector::wrapAddDrivers(void* const self, OSArray* const array, const bool doNubMatching)
{
    const auto count = array->getCount();
    for (UInt32 driverIndex = 0; driverIndex < count; driverIndex += 1) {
        OSObject* object = array->getObject(driverIndex);
        if (object == nullptr) { continue; }
        auto* dict = OSDynamicCast(OSDictionary, object);
        if (dict == nullptr) { continue; }
        auto* bundleIdentifier = OSDynamicCast(OSString, dict->getObject("CFBundleIdentifier"));
        if (bundleIdentifier == nullptr || bundleIdentifier->getLength() == 0) { continue; }

        for (size_t identifierIndex = 0; identifierIndex < singleton().driverCount; identifierIndex += 1) {
            auto& driver = singleton().drivers[identifierIndex];

            if ((singleton().matchedDrivers & getBit(identifierIndex)) != 0
                || !bundleIdentifier->isEqualTo(driver.identifier))
            {
                continue;
            }

            DBGLOG("DriverInjector", "Matched %s, injecting.", driver.identifier);

            if (array->merge(driver.personalities)) { singleton().matchedDrivers |= getBit(identifierIndex); }

            break;
        }
    }

    return FunctionCast(wrapAddDrivers, singleton().orgAddDrivers)(self, array, doNubMatching);
}
