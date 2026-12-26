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
        lilu.onKextLoadForce(&services);
        lilu.onKextLoadForce(&libs6800);
        lilu.onKextLoadForce(&libs6810);
    }

    void configure(GPUContext& gpu)
    {
        auto* pci = gpu.provider();
        WIOKit::renameDevice(pci, "GFX0");
        WIOKit::awaitPublishing(pci);
        UInt8 builtin = 0;
        pci->setProperty("built-in", &builtin, sizeof(builtin));
        if (!pci->getProperty("AAPL,slot-name")) {
            char slot[] = "Slot-1";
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
        (gpu.getASICProfile().family == Family::Navi21 ? libs6810 : libs6800).switchOff();
    }

    static const GPUContext& target() { return *NRed::singleton().naviTarget(); }
    static const char*       matchProperty()
    {
        return target().getASICProfile().family == Family::Navi21 ? "Load6800" : "Load6810";
    }
    static UInt32 enumeratedRevision(void*) { return target().getEnumRevision(); }
    static UInt16 donorID(Family family) { return family == Family::Navi21 ? 0x73BF : 0x73FF; }

    static mach_vm_address_t orgHWInfo{}, orgSubmit{}, orgSMU{};
    static bool              libsReady{false}, accelReady{false};
    static UInt32            commandCapacity{0};

    static UInt32 commandOffset(Family family)
    {
        return family == Family::Navi21 || currentKernelVersion() < MACOS_13 ? 0xAF8U : 0xB48U;
    }

    static IOReturn getHWInfo(IOService* context, void* info)
    {
        auto result = FunctionCast(getHWInfo, orgHWInfo)(context, info);
        if (result == kIOReturnSuccess && info && accelReady) {
            getMember<UInt16>(info, 4) = donorID(target().getASICProfile().family);
        }
        return result;
    }

    static CAILResult submit(void* ctx, void* cmd, void* out, void* response)
    {
        if (libsReady && ctx && cmd) {
            const auto family = target().getASICProfile().family;
            const auto offset = commandOffset(family);
            auto*      data   = getMember<UInt8*>(ctx, offset);
            auto&      length = getMember<UInt32>(cmd, 0xC);
            const bool valid  = commandCapacity && getMember<UInt64>(ctx, offset - 0x20) == commandCapacity;
            if (!data || !valid || length > commandCapacity) {
                return FunctionCast(submit, orgSubmit)(ctx, cmd, out, response);
            }
            Blob blob;
            switch (getMember<UInt32>(cmd, 0)) {
                case kPSPCommandLoadASD : blob = psp_asd; break;
                case kPSPCommandLoadTA  : blob = applicationFirmware(data, length); break;
                case kPSPCommandLoadIPFW: blob = ipFirmware(family, getMember<UInt32>(cmd, 0x10)); break;
                default                 : break;
            }
            if (blob.data && blob.size <= commandCapacity) {
                memcpy(data, blob.data, blob.size);
                length = blob.size;
            }
        }
        return FunctionCast(submit, orgSubmit)(ctx, cmd, out, response);
    }

    static CAILResult sendSMU(void* ctx, UInt32 message, UInt32 param)
    {
        if (libsReady && param == 0x10000 && (message == 0x2A || message == 0x2B)) { return kCAILResultOK; }
        return FunctionCast(sendSMU, orgSMU)(ctx, message, param);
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

    static bool framebuffer(const GPUContext& gpu, const Resolver& resolver)
    {
        const auto [patcher, id, image] = resolver;
        auto* caps =
            resolveTable<CAILAsicCapsEntry>(resolver, "__ZL20CAIL_ASIC_CAPS_TABLE", kCailAsicCapsTableHWLibsPattern);
        if (!caps) { return false; }
        if (gpu.getASICProfile().family != Family::Navi21) {
            PatternRouteRequest request{"__ZNK32AMDRadeonX6000_AmdAsicInfoNavi2327getEnumeratedRevisionNumberEv",
                                        enumeratedRevision};
            if (!request.route(patcher, id, image.start, image.size)) { return false; }
        }
        CAILAsicCapsEntry entry{};
        fillCaps(gpu, entry);
        return X6000FB::installCaps(patcher, id, image.start, image.size, caps, entry);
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
        PatternRouteRequest route{"__ZN35AMDRadeonX6000_AMDAccelVideoContext9getHWInfoEP13sHardwareInfo", getHWInfo,
                                  orgHWInfo};
        if (!route.route(patcher, id, image.start, image.size)) { return false; }
        accelReady = Resolver::install([&] { return plan.verify(); }, [&] { plan.apply(); });
        return accelReady;
    }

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
            return route(psp, submit, orgSubmit, kPspCmdKmSubmitPattern14_4, kPspCmdKmSubmitMask14_4)
                   && (!n22
                       || route(smu, sendSMU, orgSMU, kSmu1107SendMessageWithParameterPattern14_4,
                                kSmu1107SendMessageWithParameterPatternMask14_4));
        }
        return route(psp, submit, orgSubmit, kPspCmdKmSubmitPattern, kPspCmdKmSubmitMask)
               && (!n22
                   || route(smu, sendSMU, orgSMU, kSmu1107SendMessageWithParameterPattern,
                            kSmu1107SendMessageWithParameterPatternMask));
    }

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
        commandCapacity = capacity;
        if (!routeHWLibs(resolver, family == Family::Navi22, modern)) { return false; }
        const auto* settings = n21                      ? goldenSettingsNavi21 :
                               family == Family::Navi22 ? goldenSettingsNavi22 :
                                                          goldenSettingsNavi23;
        libsReady =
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
        return libsReady;
    }

    void processKext(GPUContext& gpu, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        if (!id || !slide || !size) { return; }
        if (id == kextAGDP.loadIndex) {
            AGDP::singleton().processKext(patcher, id, slide, size, true);
            return;
        }
        const auto     family = gpu.getASICProfile().family;
        const Resolver resolver{patcher, id, {slide, size}};
        bool           ok;
        if (id == kextRadeonX6000Framebuffer.loadIndex) { ok = gpu.mapRegisters() && framebuffer(gpu, resolver); }
        else if (checkKernelArgument("-NRedNoAccel")) {
            return;
        }
        else if (id == services.loadIndex) {
            PatternRouteRequest match{"__ZN38AMDRadeonX6000_AMDRadeonHWServicesNavi16getMatchPropertyEv",
                                      matchProperty};
            ok = match.route(patcher, id, slide, size);
        }
        else if (id == kextRadeonX6000.loadIndex) {
            ok = accelerator(family, resolver);
        }
        else if (id == (family == Family::Navi21 ? libs6800 : libs6810).loadIndex) {
            ok = gpu.mapRegisters() && hwLibs(gpu, resolver);
        }
        else {
            return;
        }
        if (!ok) {
            patcher.clearError();
            SYSLOG("Navi", "Failed to prepare kext %zu for PCI 0x%04X", id, gpu.getDeviceID());
        }
    }

}    // namespace Navi
