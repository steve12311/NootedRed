#pragma once

#include <GPUDriversAMD/DC/SignalTypes.hpp>
#include <Headers/kern_disasm.hpp>
#include <IOKit/graphics/IOGraphicsTypes.h>
#include <NRed.hpp>
#include <RadeonImage.hpp>

namespace RecoveryFramebuffer
{
    struct Layout
    {
        UInt32 fbIndex, controller, activePath, connectedPath, flags;
        UInt32 online, linkIndex;
        UInt32 gammaTable, windowServerState;
    };

    constexpr UInt32 BootMode = 0x3000;
    constexpr UInt32 LinkCount = 0xD0;
    constexpr UInt32 MaxLinks = 4;

    constexpr char BindPanel[] = "__ZN35AMDRadeonX6000_AmdRadeonFramebuffer29initializeFixedDisplayBindingEv";
    constexpr char Report[] = "__ZN35AMDRadeonX6000_AmdRadeonFramebuffer18reportCapabilitiesEv";
    constexpr char Program[] = "__ZN35AMDRadeonX6000_AmdRadeonFramebuffer18programDisplayModeEv";
    constexpr char Gamma[] = "__ZN35AMDRadeonX6000_AmdRadeonFramebuffer13setGammaTableEjjjPvb";
    constexpr char Power[] = "__ZN35AMDRadeonX6000_AmdRadeonFramebuffer19setOutputPowerStateENS_15AmdFbPowerStateE";
    constexpr char Validate[] =
        "__ZN30AMDRadeonX6000_AmdAgdcServices20notifyModeValidationEjP28AmdDetailedTimingInformationP16AmdFbDisplayPath";

    // 两次在线状态写入和固定绑定标志指向同一套活动/已连接路径布局。
    inline bool resolveBinding(const RadeonImage::Window& binding, Layout& out)
    {
        const auto* index = RadeonImage::match(binding, "\x80\xBF????\0\x0F\x85");
        const auto* controller = RadeonImage::match(binding, "\x48\x8B\xBF????\x48\x8B\x07\x41\xBF\1\0\0\0");
        const auto* paths = RadeonImage::match(
            binding,
            "\x48\x8B\x8B????\x88\x81????\x44\x89\xB9\xD0\0\0\0\x0F\xB6\x55?\x89\x91????"
            "\x48\x8B\x8B????\x88\x81????\x44\x89\xB9\xD0\0\0\0\x89\x91????\x80\x8B????\x20");
        if (!index || !controller || !paths) { return false; }

        const auto connected = RadeonImage::read<UInt32>(paths, 3);
        const auto active = RadeonImage::read<UInt32>(paths, 33);
        const auto online = RadeonImage::read<UInt32>(paths, 9);
        const auto linkIndex = RadeonImage::read<UInt32>(paths, 26);
        const auto flags = RadeonImage::read<UInt32>(paths, 58);
        const auto owner = RadeonImage::read<UInt32>(controller, 3);
        const auto fbIndex = RadeonImage::read<UInt32>(index, 2);
        if (fbIndex < 0x100 || fbIndex >= active || connected != active + sizeof(void*)
            || flags <= connected || owner <= flags || owner >= 0x10000
            || online <= linkIndex || online >= 0x1000 || linkIndex < LinkCount + sizeof(UInt32)
            || RadeonImage::read<UInt32>(paths, 39) != online || RadeonImage::read<UInt32>(paths, 52) != linkIndex) {
            return false;
        }
        out = {fbIndex, owner, active, connected, flags, online, linkIndex, 0, 0};
        return true;
    }

    inline bool resolveGamma(const RadeonImage::Window& program, const RadeonImage::Window& gamma, Layout& layout)
    {
        const auto* state = RadeonImage::match(program, "\x8B\x80????\x83\xE0\x0F\x83\xC0\xFE");
        auto* table = RadeonImage::match(gamma, "\x48\x8B\xBB????\x48\x8B\x07\xB9\xFF\xFF\0\0\x41\x21\xCD");
        if (!table) {
            table = RadeonImage::match(gamma, "\x48\x8B\xBB????\x48\x8B\x07\x41\x0F\xB7\xF5\x41\x0F\xB7\xD4");
        }
        if (!table || !state) { return false; }
        const auto windowServerState = RadeonImage::read<UInt32>(state, 2);
        const auto gammaTable = RadeonImage::read<UInt32>(table, 3);
        if (windowServerState <= layout.online || windowServerState >= 0x1000
            || gammaTable <= layout.flags || gammaTable >= layout.controller) { return false; }
        layout.windowServerState = windowServerState;
        layout.gammaTable = gammaTable;
        return true;
    }

    static Layout layout;
    static bool layoutReady;
    static bool (*hasAccelerator)(void*);
    static UInt8 (*numLinks)(void*);
    static void* (*getLink)(void*, UInt8);
    static IOService* (*getFramebuffer)(void*, UInt8);
    static void* (*detectedStatus)(void*);
    static void* (*activeStatus)(void*);
    static IOReturn (*commitStatus)(void*, void*);
    static IOReturn (*bindPanel)(IOService*);
    static IOReturn (*originalReport)(IOService*);
    static IOReturn (*originalValidate)(void*, UInt32, void*, void*);
    static IOReturn (*originalProgram)(IOService*);
    static IOReturn (*originalPower)(IOService*, UInt32);
    static IOReturn (*originalWindowServer)(IOService*, UInt32, UInt32);
    static IOReturn (*setGamma)(IOService*, UInt32, UInt32, UInt32, void*, bool);
    static UInt16 ramp[256];

    inline bool ownsFramebuffer(IOService* fb)
    {
        if (getMember<UInt8>(fb, layout.fbIndex)) { return false; }
        for (auto* node = fb->getProvider(); node; node = node->getProvider()) {
            if (NRed::singleton().ownsIGPU(node)) { return true; }
        }
        return false;
    }

    inline bool panelDetected(void* status)
    {
        return status && (getMember<UInt8>(status, 4) & 1) && getMember<UInt32>(status, 8) == SIGNAL_TYPE_EDP;
    }

    inline void bindDetectedPanel(IOService* fb)
    {
        auto* controller = getMember<void*>(fb, layout.controller);
        auto* active = getMember<void*>(fb, layout.activePath);
        auto* connected = getMember<void*>(fb, layout.connectedPath);
        if (!controller || !active || !connected || hasAccelerator(controller)
            || (getMember<UInt8>(fb, layout.flags) & 0x30)
            || ((getMember<UInt8>(active, layout.online) | getMember<UInt8>(connected, layout.online)) & 1)) { return; }
        const auto mode = getMember<UInt32>(active, 8);
        if (mode && mode != BootMode) { return; }

        const auto count = numLinks(controller);
        if (!count || count > MaxLinks) { return; }
        void* panel = nullptr;
        void* detected = nullptr;
        UInt8 panelIndex = 0;
        for (UInt8 i = 0; i < count; ++i) {
            auto* link = getLink(controller, i);
            if (!link || getMember<UInt32>(link, 0x18) != i || (getMember<UInt8>(link, 0x47) & 1)) { return; }
            auto* status = detectedStatus(link);
            if (!panelDetected(status)) { continue; }
            if (panel || !(getMember<UInt8>(link, 0x40) & 1) || (getMember<UInt8>(link, 0x43) & 1)
                || (getMember<UInt8>(link, 0x45) & 1)) { return; }
            panel = link;
            detected = status;
            panelIndex = i;
        }
        if (!panel) { return; }
        void* paths[] = {active, connected};
        for (auto* path : paths) {
            const auto links = getMember<UInt32>(path, LinkCount);
            if (links && (links != 1 || getMember<UInt32>(path, layout.linkIndex) != panelIndex)) { return; }
        }

        const auto edidSize = getMember<UInt32>(detected, 12);
        if (getMember<UInt32>(detected, 0) != panelIndex || edidSize < 128 || edidSize > 1024 || edidSize % 128) {
            return;
        }
        // getDDCBlock 读取已提交的状态。检测结果有效时才让原驱动提交内屏 EDID。
        auto* committed = activeStatus(panel);
        if (!committed || ((!(getMember<UInt8>(committed, 4) & 1) || !getMember<UInt32>(committed, 12))
                          && commitStatus(panel, detected))) { return; }

        auto& fixedMap = getMember<UInt8>(panel, 0x47);
        const auto previous = fixedMap;
        fixedMap |= 1;
        bindPanel(fb);
        if (!(getMember<UInt8>(fb, layout.flags) & 0x20)) { fixedMap = previous; }
    }

    inline IOReturn report(IOService* fb)
    {
        if (!(getMember<UInt8>(fb, layout.flags) & 4) && ownsFramebuffer(fb)) { bindDetectedPanel(fb); }
        return originalReport(fb);
    }

    inline bool isBoundPanel(void* agdc, void* path)
    {
        auto* controller = getMember<void*>(agdc, 0x118);
        auto* fb = controller ? getFramebuffer(controller, 0) : nullptr;
        if (!fb || path != reinterpret_cast<UInt8*>(fb) + layout.connectedPath + sizeof(void*)
            || getMember<void*>(fb, layout.controller) != controller || !ownsFramebuffer(fb)
            || !(getMember<UInt8>(fb, layout.flags) & 0x20) || hasAccelerator(controller)
            || !(getMember<UInt8>(path, layout.online) & 1) || getMember<UInt32>(path, LinkCount) != 1) {
            return false;
        }
        const auto index = getMember<UInt32>(path, layout.linkIndex);
        if (index >= MaxLinks || index >= numLinks(controller)) { return false; }
        auto* link = getLink(controller, static_cast<UInt8>(index));
        return link && panelDetected(detectedStatus(link));
    }

    inline IOReturn validate(void* agdc, UInt32 index, void* timing, void* path)
    {
        const auto result = originalValidate(agdc, index, timing, path);
        // modeStatus 为零时 AGDC 返回内部错误，后续时序和带宽校验由 X6000 执行。
        return result == kIOReturnInternalError && index == 0 && timing && path && isBoundPanel(agdc, path)
            ? kIOReturnSuccess : result;
    }

    inline UInt32 cpuScanoutRequest(UInt32 value)
    {
        const auto state = value & kIOWSAA_StateMask;
        if (state <= kIOWSAA_To_Accelerated) { return value & ~(kIOWSAA_Transactional | kIOWSAA_StateMask); }
        return state <= kIOWSAA_DriverOpen ? value & ~kIOWSAA_Transactional : value;
    }

    inline IOReturn windowServer(IOService* fb, UInt32 key, UInt32 value)
    {
        if (key == kIOWindowServerActiveAttribute && __atomic_load_n(&layoutReady, __ATOMIC_ACQUIRE)
            && fb->metaCast("AMDRadeonX6000_AmdRadeonFramebuffer") && ownsFramebuffer(fb)) {
            auto* controller = getMember<void*>(fb, layout.controller);
            if (controller && !hasAccelerator(controller)) { value = cpuScanoutRequest(value); }
        }
        return originalWindowServer(fb, key, value);
    }

    inline void restoreGamma(IOService* fb)
    {
        if (!ownsFramebuffer(fb)) { return; }
        auto* controller = getMember<void*>(fb, layout.controller);
        auto* path = getMember<void*>(fb, layout.activePath);
        auto* table = getMember<void*>(fb, layout.gammaTable);
        if (!controller || !path || !table || !getMember<UInt8>(table, 0xE) || hasAccelerator(controller)) { return; }
        const auto mode = getMember<UInt32>(path, 8);
        // 首条链路的休眠字节在索引前 11 字节，各代驱动的链路记录保持该相对布局。
        if (mode && mode != BootMode && !getMember<UInt32>(path, layout.windowServerState)
            && getMember<UInt32>(path, LinkCount) == 1 && (getMember<UInt8>(path, layout.online) & 1)
            && !(getMember<UInt8>(path, layout.linkIndex - 11) & 1)) {
            setGamma(fb, 1, arrsize(ramp), 12, ramp, false);
        }
    }

    inline IOReturn program(IOService* fb)
    {
        const auto result = originalProgram(fb);
        if (result == kIOReturnSuccess) { restoreGamma(fb); }
        return result;
    }

    inline IOReturn power(IOService* fb, UInt32 state)
    {
        const auto result = originalPower(fb, state);
        if (result == kIOReturnSuccess && state == 2) { restoreGamma(fb); }
        return result;
    }

    static IOReturn (*originalWrangler)(IOService*, UInt32, unsigned long*, unsigned long, unsigned long*,
                                        unsigned long*, void*);

    inline IOReturn wrangler(IOService* self, UInt32 attribute, unsigned long* input, unsigned long size,
                             unsigned long* output, unsigned long* outputSize, void* arguments)
    {
        constexpr UInt32 LoadController = 1, LoadAccelerator = 2;
        unsigned long flags = 0;
        if (attribute == 3 && input && size == sizeof(UInt32) && (!outputSize || !*outputSize)
            && NRed::singleton().ownsIGPU(self->getProvider())) {
            memcpy(&flags, input, sizeof(UInt32));
            // 属性 3 的读取返回能力掩码，只有写入会请求加载控制器和加速器。
            if ((flags & (LoadController | LoadAccelerator)) == (LoadController | LoadAccelerator)) {
                flags &= ~LoadAccelerator;
                input = &flags;
            }
        }
        return originalWrangler(self, attribute, input, size, output, outputSize, arguments);
    }

    inline bool relocatableEntry(const RadeonImage& image, mach_vm_address_t address)
    {
        // Lilu 原样复制入口指令。为不受 kext 距离限制，验证完整的 14 字节长跳转覆盖区。
        if (!image.contains(address, 14 + 32)) { return false; }
        for (size_t offset = 0; offset < 14;) {
            Disassembler::hde_t instruction{};
            const auto length = Disassembler::hdeDisasm(address + offset, &instruction);
            if (!length || (instruction.flags & (F_ERROR | F_RELATIVE))
                || ((instruction.flags & F_MODRM) && !instruction.modrm_mod && instruction.modrm_rm == 5)
                || instruction.opcode == 0xC2 || instruction.opcode == 0xC3) { return false; }
            offset += length;
        }
        return true;
    }

    template<typename Function>
    inline void route(const RadeonImage::Resolver& resolver, const char* symbol, Function replacement, Function& original)
    {
        const auto address = resolver.symbol(symbol);
        KernelPatcher::RouteRequest request{nullptr, replacement, original};
        request.from = address;
        const bool installed = relocatableEntry(resolver.image, address)
            && resolver.patcher.routeMultiple(resolver.id, &request, 1, resolver.image.start, resolver.image.size)
            && original;
        resolver.patcher.clearError();
        SYSLOG_COND(!installed, "X6000FB", "Recovery route unavailable for %s", symbol);
    }

    inline void installWindowServer(const RadeonImage::Resolver& resolver)
    {
        route(resolver, "__ZN13IOFramebuffer16setWSAAAttributeEjj", windowServer, originalWindowServer);
    }

    inline void install(const RadeonImage::Resolver& resolver)
    {
        route(resolver,
              "__ZN29AMDRadeonX6000_AmdGpuWrangler24vendor_doDeviceAttributeEjPmmS0_S0_P25IOExternalMethodArguments",
              wrangler, originalWrangler);

        const auto binding = resolver.symbol(BindPanel);
        constexpr size_t BindingWindow = 0xD0;
        if (!resolver.image.contains(binding, BindingWindow)
            || !resolveBinding({reinterpret_cast<UInt8*>(binding), BindingWindow}, layout)) {
            SYSLOG("X6000FB", "Recovery panel binding layout unavailable");
            return;
        }
        bindPanel = reinterpret_cast<decltype(bindPanel)>(binding);
        hasAccelerator = reinterpret_cast<decltype(hasAccelerator)>(
            resolver.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController20doesAcceleratorExistEv"));
        numLinks = reinterpret_cast<decltype(numLinks)>(
            resolver.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController11getNumLinksEv"));
        getLink = reinterpret_cast<decltype(getLink)>(
            resolver.symbol("__ZNK34AMDRadeonX6000_AmdRadeonController7getLinkEh"));
        getFramebuffer = reinterpret_cast<decltype(getFramebuffer)>(
            resolver.symbol("__ZN34AMDRadeonX6000_AmdRadeonController14getFramebufferEh"));
        detectedStatus = reinterpret_cast<decltype(detectedStatus)>(
            resolver.symbol("__ZN22AMDRadeonX6000_AmdLink22getConnectedLinkStatusEv"));
        activeStatus = reinterpret_cast<decltype(activeStatus)>(
            resolver.symbol("__ZN22AMDRadeonX6000_AmdLink19getActiveLinkStatusEv"));
        commitStatus = reinterpret_cast<decltype(commitStatus)>(
            resolver.symbol("__ZN22AMDRadeonX6000_AmdLink16commitLinkStatusEP18DetectedLinkStatus"));
        if (!hasAccelerator || !numLinks || !getLink || !getFramebuffer || !detectedStatus || !activeStatus
            || !commitStatus) {
            SYSLOG("X6000FB", "Recovery panel binding symbols unavailable");
            return;
        }
        route(resolver, Report, report, originalReport);
        route(resolver, Validate, validate, originalValidate);
        __atomic_store_n(&layoutReady, true, __ATOMIC_RELEASE);

        const auto gamma = resolver.symbol(Gamma);
        if (!resolveGamma(resolver.method(Program), resolver.image.method(gamma), layout)) {
            SYSLOG("X6000FB", "Recovery gamma layout unavailable");
            return;
        }
        setGamma = reinterpret_cast<decltype(setGamma)>(gamma);
        for (unsigned i = 0; i < arrsize(ramp); ++i) { ramp[i] = static_cast<UInt16>((i * 4095U + 127U) / 255U); }
        route(resolver, Program, program, originalProgram);
        route(resolver, Power, power, originalPower);
    }
}
