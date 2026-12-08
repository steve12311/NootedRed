// 按系统内存预算报告可分页图形资源的容量。

#include <Headers/kern_api.hpp>
#include <Headers/kern_util.hpp>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <PenguinWizardry/PatcherPlus.hpp>
#include <UMA.hpp>
#include <UMAProfiles.hpp>

namespace
{
    enum class State : UInt32 { Waiting = 1, Unsupported, InvalidABI, RouteFailed, Ready };

    const char* acceleratorPath =
        "/System/Library/Extensions/IOAcceleratorFamily2.kext/Contents/MacOS/IOAcceleratorFamily2";
    KernelPatcher::KextInfo acceleratorKext{
        "com.apple.iokit.IOAcceleratorFamily2", &acceleratorPath, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
    };

    struct Image
    {
        size_t id;
        mach_vm_address_t address;
        size_t size;

        const UInt8* bytes(mach_vm_address_t start, size_t length = 1) const
        {
            if (!address || start < address || start - address > size || length > size - (start - address)) {
                return nullptr;
            }
            return reinterpret_cast<const UInt8*>(start);
        }

        mach_vm_address_t resolve(KernelPatcher& patcher, const char* name) const
        {
            mach_vm_address_t symbol{0};
            PenguinWizardry::PatternSolveRequest request{name, symbol};
            if (request.solve(patcher, id, address, size)) { return symbol; }
            patcher.clearError();
            return 0;
        }

        template<size_t N>
        bool matches(mach_vm_address_t symbol, const UInt8 (&pattern)[N], const UInt8* mask = nullptr) const
        {
            const auto* code = bytes(symbol, N);
            size_t offset{0};
            return code && KernelPatcher::findPattern(pattern, mask, N, code, N, &offset);
        }
    };

    bool requested{false};
    State state{};
    Image x5000{}, acceleratorFamily{};
    mach_vm_address_t originalGetConfig{0};
    mach_vm_address_t acceleratorVTable{0};
    mach_vm_address_t wiredBudgetMethod{0};
    bool ready{false};
    UInt64 reportedBudget{0};

    void publish(State value)
    {
        if (state == value) { return; }
        state = value;
        NRed::singleton().setProp32("NRedUMAState", static_cast<UInt32>(value));
    }

    IOReturn getDeviceConfig(const void* device, UInt8* output)
    {
        const auto result = FunctionCast(getDeviceConfig, originalGetConfig)(device, output);
        if (result != kIOReturnSuccess || !output || !__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) { return result; }

        IOService* accelerator;
        memcpy(&accelerator, static_cast<const UInt8*>(device) + UMAProfiles::DeviceAcceleratorOffset,
               sizeof(accelerator));
        if (!accelerator) { return result; }

        mach_vm_address_t vtable;
        memcpy(&vtable, static_cast<const void*>(accelerator), sizeof(vtable));
        if (vtable != acceleratorVTable || !NRed::singleton().ownsIGPU(accelerator->getProvider())) { return result; }

        mach_vm_address_t method;
        memcpy(&method, reinterpret_cast<const void*>(vtable + UMAProfiles::WiredBudgetSlot), sizeof(method));
        if (method != wiredBudgetMethod) { return result; }

        const auto budget = UMAProfiles::applyTextureBudget(output);
        if (budget && __atomic_exchange_n(&reportedBudget, budget, __ATOMIC_RELAXED) != budget) {
            accelerator->setProperty("NRedUMATextureBudgetBytes", budget, 64);
        }
        return result;
    }

    void install(KernelPatcher& patcher)
    {
        using namespace UMAProfiles;
        const auto config = acceleratorFamily.resolve(patcher, ConfigSymbol);
        const auto wired = acceleratorFamily.resolve(patcher, WiredBudgetSymbol);
        const auto texture = x5000.resolve(patcher, TextureMemorySymbol);
        const auto table = x5000.resolve(patcher, AcceleratorVTable);
        constexpr size_t TableGuardSize = VTableHeaderSize + WiredBudgetSlot + sizeof(mach_vm_address_t);
        const auto* slots = x5000.bytes(table, TableGuardSize);
        if (!acceleratorFamily.matches(config, ConfigCode, ConfigMask.bytes)
            || !acceleratorFamily.matches(wired, WiredBudgetCode) || !x5000.bytes(texture) || !slots) {
            publish(State::InvalidABI);
            return;
        }

        mach_vm_address_t textureSlot, wiredSlot;
        memcpy(&textureSlot, slots + VTableHeaderSize + TextureMemorySlot, sizeof(textureSlot));
        memcpy(&wiredSlot, slots + VTableHeaderSize + WiredBudgetSlot, sizeof(wiredSlot));
        if (textureSlot != texture || wiredSlot != wired) {
            publish(State::InvalidABI);
            return;
        }

        wiredBudgetMethod = wired;
        acceleratorVTable = table + VTableHeaderSize;
        KernelPatcher::RouteRequest route{nullptr, getDeviceConfig, originalGetConfig};
        route.from = config;
        if (!patcher.routeMultipleLong(acceleratorFamily.id, &route, 1, acceleratorFamily.address,
                                       acceleratorFamily.size)) {
            patcher.clearError();
            publish(State::RouteFailed);
            return;
        }

        __atomic_store_n(&ready, true, __ATOMIC_RELEASE);
        publish(State::Ready);
    }
}

bool UMA::kernelReady() { return __atomic_load_n(&ready, __ATOMIC_ACQUIRE); }

bool UMA::enabled() { return requested && UMAProfiles::supports(currentKernelVersion().major()); }

void UMA::init()
{
    requested = checkKernelArgument("-NRedUMA");
    if (requested && UMAProfiles::supports(currentKernelVersion().major())) { lilu.onKextLoadForce(&acceleratorKext); }
}

void UMA::processKext(KernelPatcher& patcher, const size_t id, const mach_vm_address_t address, const size_t size)
{
    if (!requested || (id != kextRadeonX5000.loadIndex && id != acceleratorKext.loadIndex)
        || state == State::Ready || state == State::InvalidABI || state == State::RouteFailed
        || state == State::Unsupported) {
        return;
    }

    if (!UMAProfiles::supports(currentKernelVersion().major()) || !ASICProfile::find(NRed::singleton().getDeviceID())) {
        publish(State::Unsupported);
        return;
    }

    if (!address || !size || size > ~mach_vm_address_t{0} - address) {
        publish(State::InvalidABI);
        return;
    }

    (id == kextRadeonX5000.loadIndex ? x5000 : acceleratorFamily) = {id, address, size};
    if (x5000.address && acceleratorFamily.address) { install(patcher); }
    else { publish(State::Waiting); }
}
