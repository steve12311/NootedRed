// Copyright © 2023-2024 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.
// 从 NootRX 3502570 移植，复用 NootedRed 的映像注册、设备上下文和 CAIL 类型。

#include <AGDP.hpp>
#include <GPUDriversAMD/CAIL/ASICCaps.hpp>
#include <GPUDriversAMD/CAIL/DevCaps.hpp>
#include <GPUDriversAMD/CAIL/DeviceType.hpp>
#include <GPUDriversAMD/Family.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_iokit.hpp>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <Navi/Driver.hpp>
#include <Navi/Firmware.hpp>
#include <Navi/GoldenSettings.hpp>
#include <Navi/Model.hpp>
#include <Navi/NaviVCN.hpp>
#include <Navi/PatchPlan.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <X6000FB.hpp>

namespace Navi
{

    using PenguinWizardry::PatternRouteRequest;
    using Resolver = RadeonImage::Resolver;

    static const char* servicesPath =
        "/System/Library/Extensions/AMDRadeonX6000HWServices.kext/Contents/MacOS/AMDRadeonX6000HWServices";
    static const char* path6800 = "/System/Library/Extensions/AMDRadeonX6000HWServices.kext/Contents/PlugIns/"
                                  "AMDRadeonX6800HWLibs.kext/Contents/MacOS/AMDRadeonX6800HWLibs";
    static const char* path6810 = "/System/Library/Extensions/AMDRadeonX6000HWServices.kext/Contents/PlugIns/"
                                  "AMDRadeonX6810HWLibs.kext/Contents/MacOS/AMDRadeonX6810HWLibs";
    static KernelPatcher::KextInfo services{"com.apple.kext.AMDRadeonX6000HWServices", &servicesPath, 1, {true}};
    static KernelPatcher::KextInfo libs6800{"com.apple.kext.AMDRadeonX6800HWLibs", &path6800, 1, {true}};
    static KernelPatcher::KextInfo libs6810{"com.apple.kext.AMDRadeonX6810HWLibs", &path6810, 1, {true}};

    void registerKexts()
    {
        if (checkKernelArgument("-NRedNavi")) { lilu.onKextLoadForce(&services); }
        lilu.onKextLoadForce(&libs6800);
        lilu.onKextLoadForce(&libs6810);
    }

    static void configureDevice(GPUContext& gpu, bool second)
    {
        auto* pci = gpu.provider();
        WIOKit::renameDevice(pci, second ? "GFX1" : "GFX0");
        WIOKit::awaitPublishing(pci);
        UInt8 builtin = 0;
        pci->setProperty("built-in", &builtin, sizeof(builtin));
        if (!pci->getProperty("AAPL,slot-name")) {
            char slot[] = "Slot-1";
            if (second) { slot[5] = '2'; }
            pci->setProperty("AAPL,slot-name", slot, sizeof(slot));
        }
        const auto* model     = getBranding(gpu.getDeviceID(), gpu.getPciRevision());
        const bool  pro       = !strncmp(model, "AMD Radeon Pro ", 15);
        const auto  setString = [pci](const char* key, const char* value)
        {
            if (!pci->getProperty(key)) {
                pci->setProperty(key, const_cast<char*>(value), static_cast<UInt32>(strlen(value) + 1));
            }
        };
        setString("model", model);
        setString("ATY,FamilyName", pro ? "Radeon Pro" : "Radeon RX");
        setString("ATY,DeviceName", model + (pro ? 15 : 14));
    }

    void configure(const Targets& targets)
    {
        if (targets.x6800) { configureDevice(*targets.x6800, false); }
        else { libs6800.switchOff(); }
        if (targets.x6810) { configureDevice(*targets.x6810, targets.paired()); }
        else { libs6810.switchOff(); }
    }

    struct LibState
    {
        mach_vm_address_t orgSubmit{};
        mach_vm_address_t orgSMU{};
        UInt32            capacity{};
        Family            family{};
        bool              ready{false};
    };

    static LibState          state6800{}, state6810{};
    static mach_vm_address_t orgHWInfo{}, orgMatch{};
    static bool              accelReady{false};

    static const char* matchProperty(IOService* service)
    {
        const auto& targets = NRed::singleton().naviTargets();
        if (auto* gpu = targets.forProvider(service->getProvider())) {
            return gpu == targets.x6800 ? "Load6800" : "Load6810";
        }
        return FunctionCast(matchProperty, orgMatch)(service);
    }

    static UInt32 enumeratedRevision(void*) { return NRed::singleton().naviTargets().x6810->getEnumRevision(); }
    static UInt16 donorID(Family family) { return family == Family::Navi21 ? 0x73BF : 0x73FF; }

    static UInt32 commandOffset(Family family)
    {
        return family == Family::Navi21 || currentKernelVersion() < MACOS_13 ? 0xAF8U : 0xB48U;
    }

    static IOReturn getHWInfo(IOService* context, void* info)
    {
        auto result = FunctionCast(getHWInfo, orgHWInfo)(context, info);
        if (result == kIOReturnSuccess && info && accelReady) {
            auto& deviceID = getMember<UInt32>(info, 4);
            deviceID = NRed::singleton().naviTargets().videoDeviceID(deviceID);
        }
        return result;
    }

    template<LibState& state>
    static CAILResult submit(void* ctx, void* cmd, void* out, void* response)
    {
        if (state.ready && ctx && cmd) {
            const auto family = state.family;
            const auto offset = commandOffset(family);
            auto*      data   = getMember<UInt8*>(ctx, offset);
            auto&      length = getMember<UInt32>(cmd, 0xC);
            const bool valid  = state.capacity && getMember<UInt64>(ctx, offset - 0x20) == state.capacity;
            if (!data || !valid || length > state.capacity) {
                return FunctionCast(submit<state>, state.orgSubmit)(ctx, cmd, out, response);
            }
            Blob blob;
            switch (getMember<UInt32>(cmd, 0)) {
                case kPSPCommandLoadASD : blob = psp_asd; break;
                case kPSPCommandLoadTA  : blob = applicationFirmware(data, length); break;
                case kPSPCommandLoadIPFW: blob = ipFirmware(family, getMember<UInt32>(cmd, 0x10)); break;
                default                 : break;
            }
            if (blob.data && blob.size <= state.capacity) {
                memcpy(data, blob.data, blob.size);
                length = blob.size;
            }
        }
        return FunctionCast(submit<state>, state.orgSubmit)(ctx, cmd, out, response);
    }

    template<LibState& state>
    static CAILResult sendSMU(void* ctx, UInt32 message, UInt32 param)
    {
        if (state.ready && param == 0x10000 && (message == 0x2A || message == 0x2B)) { return kCAILResultOK; }
        return FunctionCast(sendSMU<state>, state.orgSMU)(ctx, message, param);
    }

    template<typename T>
    static bool inside(const RadeonImage& image, const T* entry)
    {
        const auto address = reinterpret_cast<mach_vm_address_t>(entry);
        return address % alignof(T) == 0 && image.contains(address, sizeof(T));
    }

    template<typename T, size_t N>
    static T* resolveTable(const Resolver& resolver, const char* name, const UInt8 (&pattern)[N])
    {
        const auto image = resolver.image;
        auto*      table = reinterpret_cast<T*>(resolver.symbol(name));
        if (!table) {
            const RadeonImage::Window window{reinterpret_cast<UInt8*>(image.start), image.size};
            table = reinterpret_cast<T*>(window.find(pattern));
        }
        return inside(image, table) ? table : nullptr;
    }

    static void fillCaps(const GPUContext& gpu, CAILAsicCapsEntry& caps)
    {
        caps.familyId    = AMD_FAMILY_NAVI;
        caps.deviceId    = gpu.getDeviceID();
        caps.revision    = gpu.getDevRevision();
        caps.extRevision = static_cast<UInt32>(gpu.getEnumRevision()) + caps.revision;
        caps.pciRevision = gpu.getPciRevision();
        caps.ddiCaps     = ddiCapsNavi2Universal;
    }

    static bool framebuffer(const Targets& targets, const Resolver& resolver)
    {
        const auto [patcher, id, image] = resolver;
        auto* caps =
            resolveTable<CAILAsicCapsEntry>(resolver, "__ZL20CAIL_ASIC_CAPS_TABLE", kCailAsicCapsTableHWLibsPattern);
        auto* primary = targets.first();
        auto* other   = targets.x6800 ? targets.x6810 : nullptr;
        if (!caps || !primary || !primary->mapRegisters() || (other && !other->mapRegisters())) { return false; }
        if (targets.x6810 && targets.x6810->getASICProfile().family == Family::Navi22) {
            PatternRouteRequest request{"__ZNK32AMDRadeonX6000_AmdAsicInfoNavi2327getEnumeratedRevisionNumberEv",
                                        enumeratedRevision};
            if (!request.route(patcher, id, image.start, image.size)) { return false; }
        }
        CAILAsicCapsEntry first{}, second{};
        fillCaps(*primary, first);
        if (other) { fillCaps(*other, second); }
        return X6000FB::installCaps(patcher, id, image.start, image.size, caps, first,
                                    other ? &second : nullptr, targets.exclusive);
    }

    static bool accelerator(Family family, const Resolver& resolver)
    {
        const auto [patcher, id, image] = resolver;
        PatchPlan plan{image};
        if (family == Family::Navi22 && currentKernelVersion() >= MACOS_13
            && !plan.add(kHwlConvertChipFamilyOriginal, kHwlConvertChipFamilyPatched,
                         kHwlConvertChipFamilyOriginalMask))
        {
            return false;
        }
        const auto method = resolver.symbol("__ZN35AMDRadeonX6000_AMDAccelVideoContext9getHWInfoEP13sHardwareInfo");
        auto*      entry  = videoInfoEntry(image, method);
        if (!entry) { return false; }
        KernelPatcher::RouteRequest route{nullptr, getHWInfo, orgHWInfo};
        route.from = reinterpret_cast<mach_vm_address_t>(entry);
        if (!patcher.routeMultipleShort(id, &route, 1, image.start, image.size) || !orgHWInfo) { return false; }
        accelReady = Resolver::install([&] { return plan.verify(); }, [&] { plan.apply(); });
        return accelReady;
    }

    template<LibState& state>
    static bool routeHWLibs(const Resolver& resolver, bool n22, bool modern)
    {
        const auto [patcher, id, image] = resolver;
        const auto route =
            [&](const char* symbol, auto callback, mach_vm_address_t& original, const auto& pattern, const auto& mask)
        {
            PatternRouteRequest request{symbol, callback, original, pattern, mask};
            return request.route(patcher, id, image.start, image.size, true);
        };
        const char* psp = "_psp_cmd_km_submit";
        const char* smu = "_smu_11_0_7_send_message_with_parameter";
        if (modern) {
            return route(psp, submit<state>, state.orgSubmit, kPspCmdKmSubmitPattern14_4, kPspCmdKmSubmitMask14_4)
                   && (!n22
                       || route(smu, sendSMU<state>, state.orgSMU, kSmu1107SendMessageWithParameterPattern14_4,
                                kSmu1107SendMessageWithParameterPatternMask14_4));
        }
        return route(psp, submit<state>, state.orgSubmit, kPspCmdKmSubmitPattern, kPspCmdKmSubmitMask)
               && (!n22
                   || route(smu, sendSMU<state>, state.orgSMU, kSmu1107SendMessageWithParameterPattern,
                            kSmu1107SendMessageWithParameterPatternMask));
    }

    template<LibState& state>
    static bool hwLibs(const GPUContext& gpu, const Resolver& resolver)
    {
        const auto image  = resolver.image;
        const auto family = gpu.getASICProfile().family;
        const bool n21    = family == Family::Navi21;
        const bool modern = currentKernelVersion() >= MACOS_14_4;
        auto*      types = resolveTable<AMDDeviceTypeEntry>(resolver, "__ZL15deviceTypeTable", kDeviceTypeTablePattern);
        auto*      caps =
            resolveTable<CAILAsicCapsEntry>(resolver, "__ZL20CAIL_ASIC_CAPS_TABLE", kCailAsicCapsTableHWLibsPattern);
        auto* dev = resolveTable<AMDDeviceCapabilities>(resolver, "_DeviceCapabilityTbl", kDeviceCapabilityTblPattern);
        auto* init =
            resolveTable<CAILAsicCapsInitEntry>(resolver, "_CAILAsicCapsInitTable", kCAILAsicCapsInitTablePattern);
        if (!types || !caps || !dev) { return false; }
        const auto donor = donorID(family);
        while (inside(image, caps) && caps->deviceId != 0xFFFFFFFF) {
            if (caps->familyId == AMD_FAMILY_NAVI && caps->deviceId == donor) { break; }
            ++caps;
        }
        while (inside(image, dev) && dev->familyId) {
            if (dev->familyId == AMD_FAMILY_NAVI && dev->deviceId == donor) { break; }
            ++dev;
        }
        const auto valid = [&]
        {
            return inside(image, caps) && caps->familyId == AMD_FAMILY_NAVI && caps->deviceId == donor
                   && inside(image, dev) && dev->familyId == AMD_FAMILY_NAVI && dev->deviceId == donor
                   && inside(image, dev->asicGoldenSettings);
        };
        if (!valid()) { return false; }

        PatchPlan plan{image};
        if (!planHWLibs(plan, family, currentKernelVersion().majorMatches(MACOS_11), currentKernelVersion() >= MACOS_13,
                        modern))
        {
            return false;
        }
        const auto boot     = bootFirmware(family);
        const auto offset   = commandOffset(family);
        const auto capacity = pspCapacity(resolver.method("_psp_allocate_private_mem", 0x100), offset);
        if (!capacity) {
            SYSLOG("Navi", "Unrecognized PSP buffer layout, leaving HWLibs unchanged");
            return false;
        }
        const auto redirect = [&](Blob blob, UInt32 length, UInt32 mask = 0xFFFFFFFF)
        { return plan.redirectFirmware(length, mask, blob.data, blob.size, offset, capacity); };
        if (!redirect(boot.keyDatabase, n21 ? 0x1310 : 0x1070) || !redirect(boot.sos, 0x14350)
            || !redirect(boot.systemDriver, n21 ? 0x770 : 0x10790, n21 ? 0xFFFC0FFF : 0xFFFF0FFF)
            || !redirect(boot.tos, 0x3A0))
        {
            SYSLOG("Navi", "PSP firmware copy verification failed, leaving HWLibs unchanged");
            return false;
        }
        state.capacity = capacity;
        state.family   = family;
        if (!routeHWLibs<state>(resolver, family == Family::Navi22, modern)) { return false; }
        const auto* settings = n21                      ? goldenSettingsNavi21 :
                               family == Family::Navi22 ? goldenSettingsNavi22 :
                                                          goldenSettingsNavi23;
        state.ready =
            Resolver::install([&] { return valid() && plan.verify(); },
                              [&]
                              {
                                  plan.apply();
                                  *types = {gpu.getDeviceID(), n21 ? kAMDDeviceTypeNavi21 : kAMDDeviceTypeNavi23};
                                  fillCaps(gpu, *caps);
                                  if (init) {
                                      *init = {AMD_FAMILY_NAVI,
                                               gpu.getDeviceID(),
                                               gpu.getDevRevision(),
                                               caps->extRevision,
                                               gpu.getPciRevision(),
                                               caps->ddiCaps,
                                               nullptr};
                                  }
                                  dev->deviceId                           = gpu.getDeviceID();
                                  dev->extRevision                        = caps->extRevision;
                                  dev->revision                           = DEVICE_CAP_ENTRY_REV_DONT_CARE;
                                  dev->enumRevision                       = DEVICE_CAP_ENTRY_REV_DONT_CARE;
                                  dev->asicGoldenSettings->goldenSettings = settings;
                              });
        return state.ready;
    }

    void processVideo(const Targets& targets, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        if (!targets || !id || !slide || !size) { return; }
        if (id == kextRadeonX6000.loadIndex) { VCN3::install(targets, {patcher, id, {slide, size}}); }
        else if (targets.x6800 && id == libs6800.loadIndex) { VCN3::setHWLibs(true, {slide, size}); }
        else if (targets.x6810 && id == libs6810.loadIndex) { VCN3::setHWLibs(false, {slide, size}); }
    }

    void processKext(const Targets& targets, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        if (!targets || !id || !slide || !size) { return; }
        if (id == kextAGDP.loadIndex) {
            AGDP::singleton().processKext(patcher, id, slide, size, true);
            return;
        }
        const Resolver resolver{patcher, id, {slide, size}};
        bool           ok;
        if (id == kextRadeonX6000Framebuffer.loadIndex) { ok = framebuffer(targets, resolver); }
        else if (checkKernelArgument("-NRedNoAccel")) {
            return;
        }
        else if (id == services.loadIndex) {
            PatternRouteRequest match{"__ZN38AMDRadeonX6000_AMDRadeonHWServicesNavi16getMatchPropertyEv",
                                      matchProperty, orgMatch};
            ok = match.route(patcher, id, slide, size);
        }
        else if (id == kextRadeonX6000.loadIndex) {
            ok = accelerator(targets.first()->getASICProfile().family, resolver);
        }
        else if (targets.x6800 && id == libs6800.loadIndex) {
            ok = targets.x6800->mapRegisters() && hwLibs<state6800>(*targets.x6800, resolver);
        }
        else if (targets.x6810 && id == libs6810.loadIndex) {
            ok = targets.x6810->mapRegisters() && hwLibs<state6810>(*targets.x6810, resolver);
        }
        else {
            return;
        }
        if (!ok) {
            patcher.clearError();
            SYSLOG("Navi", "Failed to prepare kext %zu (X6800 PCI 0x%04X, X6810 PCI 0x%04X)", id,
                   targets.x6800 ? targets.x6800->getDeviceID() : 0, targets.x6810 ? targets.x6810->getDeviceID() : 0);
        }
    }

}    // namespace Navi
