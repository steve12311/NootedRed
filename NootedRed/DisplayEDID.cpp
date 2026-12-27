// OpenCore DeviceProperties 按端口 EDID 覆盖（兼容 AAPL0X,override-no-connect / @X,override-no-connect）。
#include <DisplayEDID.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOLocks.h>
#include <NRed.hpp>
#include <libkern/c++/OSData.h>

namespace
{
    using namespace DisplayEDID;

    struct Entry
    {
        UInt32 length{};
        UInt8  bytes[MaxCapacity]{};
    };

    Layout            layout{};
    Entry             overrides[Ports]{};
    mach_vm_address_t originalInstantiate{}, originalFree{}, originalReadEdid{};
    IOLock*           lock{};
    const void*       ownedHelper{};
    UInt32            configuredMask{}, appliedMask{};
    bool              enabled{};

    bool loadPortOverride(UInt32 port, UInt32& rejectedMask)
    {
        char primaryKey[] = "AAPL00,override-no-connect";
        char aliasKey[]   = "@0,override-no-connect";
        primaryKey[5]     = static_cast<char>('0' + port);
        aliasKey[1]       = static_cast<char>('0' + port);

        auto& red = NRed::singleton();
        auto* obj = red.copyIGPUProperty(primaryKey);
        if (!obj) { obj = red.copyIGPUProperty(aliasKey); }
        if (!obj) { return false; }

        bool ok = false;
        if (const auto* data = OSDynamicCast(OSData, obj)) {
            const auto  len = data->getLength();
            const auto* ptr = static_cast<const UInt8*>(data->getBytesNoCopy());
            if (validEDID(ptr, len)) {
                overrides[port].length = static_cast<UInt32>(len);
                memcpy(overrides[port].bytes, ptr, len);
                ok = true;
            }
        }
        if (!ok) { rejectedMask |= (1U << port); }
        obj->release();
        return ok;
    }

    IOReturn wrapInstantiate(void* helper)
    {
        const auto result = FunctionCast(wrapInstantiate, originalInstantiate)(helper);
        if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) || result != kIOReturnSuccess || !helper) {
            return result;
        }
        const auto* pci = static_cast<const IOService*>(layout.pciDevice(helper));
        if (NRed::singleton().ownsIGPU(pci)) {
            IOLockLock(lock);
            ownedHelper = helper;
            IOLockUnlock(lock);
        }
        return result;
    }

    void wrapFree(void* helper)
    {
        if (__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) && helper) {
            IOLockLock(lock);
            if (ownedHelper == helper) { ownedHelper = nullptr; }
            IOLockUnlock(lock);
        }
        FunctionCast(wrapFree, originalFree)(helper);
    }

    UInt32 wrapReadEdid(UInt8* ddc)
    {
        const auto nativeLen = FunctionCast(wrapReadEdid, originalReadEdid)(ddc);
        if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE) || !ddc) { return nativeLen; }

        UInt32 port = Invalid;
        IOLockLock(lock);
        if (ownedHelper) {
            port = layout.portForDdc(layout.displayCore(ownedHelper), ddc);
        }
        IOLockUnlock(lock);

        if (port >= Ports || overrides[port].length == 0) { return nativeLen; }
        // 外接接口未插线时不伪造连接；端口 0（内屏）支持无连接回退注入。
        if (port != 0 && !validLength(nativeLen)) { return nativeLen; }

        const auto len = overrides[port].length;
        memset(ddc + layout.ddcBuffer, 0, layout.ddcCapacity);
        memcpy(ddc + layout.ddcBuffer, overrides[port].bytes, len);
        memcpy(ddc + layout.ddcLength, &len, sizeof(len));

        const UInt32 bit  = 1U << port;
        const UInt32 prev = __atomic_fetch_or(&appliedMask, bit, __ATOMIC_RELAXED);
        if ((prev & bit) == 0) {
            // 并发端口可能先发布较新的掩码，写入后复核以免旧值覆盖它。
            UInt32 mask = prev | bit;
            for (;;) {
                NRed::singleton().setProp32("NRedEDIDOverrideApplied", mask);
                const auto latest = __atomic_load_n(&appliedMask, __ATOMIC_RELAXED);
                if (latest == mask) { break; }
                mask = latest;
            }
        }
        return len;
    }
}

void DisplayEDID::install(const RadeonImage::Resolver& resolver, UInt32 major, bool disabled)
{
    if (disabled || major < 23 || major > 25) { return; }

    auto& red = NRed::singleton();
    configuredMask = 0;
    appliedMask    = 0;
    ownedHelper    = nullptr;
    for (auto& entry : overrides) { entry = {}; }

    UInt32 rejectedMask = 0;
    for (UInt32 port = 0; port < Ports; ++port) {
        if (loadPortOverride(port, rejectedMask)) {
            configuredMask |= (1U << port);
        }
    }
    if (rejectedMask != 0) { red.setProp32("NRedEDIDOverrideRejected", rejectedMask); }
    if (configuredMask == 0) { return; }

    red.setProp32("NRedEDIDOverrideConfigured", configuredMask);
    auto* readEdid = resolve(resolver, layout);
    if (!readEdid || !(lock = IOLockAlloc())) {
        red.setProp32("NRedEDIDOverrideState", 2);
        return;
    }

    KernelPatcher::RouteRequest routes[] = {
        {Instantiate, wrapInstantiate, originalInstantiate},
        {Free, wrapFree, originalFree},
        {nullptr, wrapReadEdid, originalReadEdid},
    };
    routes[2].from = reinterpret_cast<mach_vm_address_t>(readEdid);
    if (!resolver.patcher.routeMultiple(resolver.id, routes, 3, resolver.image.start, resolver.image.size)) {
        resolver.patcher.clearError();
        IOLockFree(lock);
        lock = nullptr;
        red.setProp32("NRedEDIDOverrideState", 3);
        return;
    }

    __atomic_store_n(&enabled, true, __ATOMIC_RELEASE);
    red.setProp32("NRedEDIDOverrideState", 1);
}
