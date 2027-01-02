// 按系统内存预算报告可分页图形资源的容量，并在受管核显上执行分层式 UMA 放置。

#include <Headers/kern_api.hpp>
#include <Headers/kern_mach.hpp>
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

        UMAProfiles::Span method(mach_vm_address_t symbol) const
        {
            if (!bytes(symbol)) { return {}; }
            return UMAProfiles::Span::method(reinterpret_cast<const UInt8*>(symbol), size - (symbol - address));
        }

        mach_vm_address_t resolve(KernelPatcher& patcher, const char* name) const
        {
            mach_vm_address_t symbol{0};
            PenguinWizardry::PatternSolveRequest request{name, symbol};
            if (request.solve(patcher, id, address, size)) { return symbol; }
            patcher.clearError();
            return 0;
        }

        mach_vm_address_t* uniqueSlot(mach_vm_address_t tableSymbol, mach_vm_address_t target,
                                      size_t* slotIndex = nullptr) const
        {
            if (!tableSymbol || !target || tableSymbol % sizeof(mach_vm_address_t)
                || !bytes(tableSymbol, UMAProfiles::VTableHeaderSize + sizeof(mach_vm_address_t))) {
                return nullptr;
            }
            const mach_vm_address_t body = tableSymbol + UMAProfiles::VTableHeaderSize;
            mach_vm_address_t* matched = nullptr;
            size_t matchedIndex = 0;
            for (size_t i = 0; i < UMAProfiles::MaxVTableSlots; ++i) {
                if (!bytes(body, (i + 1) * sizeof(mach_vm_address_t))) { return nullptr; }
                auto* slot = reinterpret_cast<mach_vm_address_t*>(body) + i;
                if (!*slot) {
                    if (matched && slotIndex) { *slotIndex = matchedIndex; }
                    return matched;
                }
                if (*slot == target) {
                    if (matched) { return nullptr; }
                    matched = slot;
                    matchedIndex = i;
                }
            }
            return nullptr;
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
    UMAProfiles::PlacementLayout layout{};
    mach_vm_address_t originalGetConfig{0};
    mach_vm_address_t originalBatchMapPrepare{0};
    void (*originalPopulateConfig)(IOService*, UInt8*){nullptr};
    bool (*originalResourcePrepare)(void*){nullptr};
    bool (*resourceFallback)(void*){nullptr};
    void* (*getStorageResource)(void*){nullptr};
    UInt64 (*queryFreeVidMemory)(const void*){nullptr};
    mach_vm_address_t acceleratorVTable{0};
    mach_vm_address_t vidMemoryVTable{0};
    mach_vm_address_t wiredBudgetMethod{0};
    bool ready{false};
    UInt64 reportedBudget{0};

    void publish(State value)
    {
        if (state == value) { return; }
        state = value;
        NRed::singleton().setProp32("NRedUMAState", static_cast<UInt32>(value));
    }

    bool ownsAccelerator(const IOService* accelerator)
    {
        if (!accelerator) { return false; }
        const auto vtable = UMAProfiles::readValue<mach_vm_address_t>(accelerator, 0);
        if (vtable != acceleratorVTable || !NRed::singleton().ownsIGPU(accelerator->getProvider())) { return false; }
        const auto method =
            UMAProfiles::readValue<mach_vm_address_t>(reinterpret_cast<const void*>(vtable), UMAProfiles::WiredBudgetSlot);
        return method == wiredBudgetMethod;
    }

    bool shouldOverflowStorage(const IOService* accelerator, const void* storage, const void* memory)
    {
        using namespace UMAProfiles;
        if (!storage || !memory || !accelerator || !ownsAccelerator(accelerator) || accelerator->isInactive()) {
            return false;
        }
        if (readValue<UInt32>(storage, layout.resPrepareCount) != 0
            || (readValue<UInt8>(storage, layout.resFlags0e) & (ResourceCanFallbackFlag | ResourceWiredFlag))
                   != ResourceCanFallbackFlag
            || readValue<const void*>(storage, layout.resVidMemory) != memory
            || readValue<mach_vm_address_t>(memory, 0) != vidMemoryVTable
            || (readValue<UInt8>(memory, layout.memFlags0c) & VidMemoryKindFlag) == 0
            || readValue<UInt64>(memory, layout.vidMemAllocated) != 0) {
            return false;
        }
        const auto* hwMemory = readValue<const void*>(memory, layout.vidMemHWMemory);
        if (!hwMemory) { return false; }
        const auto dedicated = readValue<UInt64>(accelerator, AccelDedicatedMemoryOffset);
        const auto requestBytes = readValue<UInt64>(memory, layout.memLength);
        const auto freeBytes = queryFreeVidMemory(hwMemory);
        return shouldOverflowToSysMemory(dedicated, freeBytes, requestBytes);
    }

    void populateAccelConfig(IOService* accelerator, UInt8* config)
    {
        originalPopulateConfig(accelerator, config);
        if (!config || !__atomic_load_n(&ready, __ATOMIC_ACQUIRE) || !ownsAccelerator(accelerator)) { return; }
        UMAProfiles::clearOrphanPoolFlags(config, layout);
    }

    bool batchMemoryMapPrepare(IOService* accelerator, void* map)
    {
        using namespace UMAProfiles;
        if (map && __atomic_load_n(&ready, __ATOMIC_ACQUIRE)
            && (readValue<UInt8>(map, layout.mapFlags10) & MapVidMemoryFlag) != 0) {
            const auto* memory = readValue<const void*>(map, layout.mapMemory);
            if (memory && (readValue<UInt8>(memory, layout.memFlags0c) & VidMemoryKindFlag) != 0
                && readValue<mach_vm_address_t>(memory, 0) == vidMemoryVTable
                && readValue<UInt64>(memory, layout.vidMemAllocated) == 0) {
                const auto* storage = readValue<const void*>(memory, layout.memResource);
                if (shouldOverflowStorage(accelerator, storage, memory)) { return false; }
            }
        }
        return FunctionCast(batchMemoryMapPrepare, originalBatchMapPrepare)(accelerator, map);
    }

    bool prepareResource(void* resource)
    {
        using namespace UMAProfiles;
        if (resource && __atomic_load_n(&ready, __ATOMIC_ACQUIRE)
            && readValue<UInt32>(resource, layout.resPrepareCount) == 0
            && (readValue<UInt8>(resource, layout.resFlags0e) & ResourceWiredFlag) == 0) {
            const auto* accelerator = readValue<const IOService*>(resource, layout.resAccelerator);
            if (ownsAccelerator(accelerator)) {
                auto* storage = getStorageResource(resource);
                const auto* memory = storage ? readValue<const void*>(storage, layout.resVidMemory) : nullptr;
                if (shouldOverflowStorage(accelerator, storage, memory)) { resourceFallback(storage); }
            }
        }
        return originalResourcePrepare(resource);
    }

    IOReturn getDeviceConfig(const void* device, UInt8* output)
    {
        const auto result = FunctionCast(getDeviceConfig, originalGetConfig)(device, output);
        if (result != kIOReturnSuccess || !output || !__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) { return result; }

        auto* accelerator = UMAProfiles::readValue<IOService*>(device, UMAProfiles::DeviceAcceleratorOffset);
        if (!ownsAccelerator(accelerator)) { return result; }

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
        const auto basePrepare = acceleratorFamily.resolve(patcher, BasePrepareSymbol);
        const auto baseFallback = acceleratorFamily.resolve(patcher, BaseFallbackSymbol);
        const auto getStorage = acceleratorFamily.resolve(patcher, GetStorageSymbol);
        const auto matchReuse = acceleratorFamily.resolve(patcher, MatchReuseSymbol);

        const auto texture = x5000.resolve(patcher, TextureMemorySymbol);
        const auto populate = x5000.resolve(patcher, PopulateConfigSymbol);
        const auto batchPrepare = x5000.resolve(patcher, BatchMapPrepareSymbol);
        const auto amdPrepare = x5000.resolve(patcher, ResourcePrepareSymbol);
        const auto amdFallback = x5000.resolve(patcher, ResourceFallbackSymbol);
        const auto allocPhysical = x5000.resolve(patcher, AllocPhysicalSymbol);
        const auto totalFree = x5000.resolve(patcher, TotalFreeMemorySymbol);
        const auto table = x5000.resolve(patcher, AcceleratorVTable);
        const auto vidTable = x5000.resolve(patcher, VidMemoryVTable);

        constexpr size_t TableGuardSize = VTableHeaderSize + WiredBudgetSlot + sizeof(mach_vm_address_t);
        const auto* slots = x5000.bytes(table, TableGuardSize);
        const auto* vidSlots = x5000.bytes(vidTable, VTableHeaderSize + 2 * sizeof(mach_vm_address_t));
        if (!acceleratorFamily.matches(config, ConfigCode, ConfigMask.bytes)
            || !acceleratorFamily.matches(wired, WiredBudgetCode) || !x5000.bytes(texture) || !slots || !vidSlots
            || readValue<mach_vm_address_t>(vidSlots, VTableHeaderSize) == 0) {
            publish(State::InvalidABI);
            return;
        }

        const auto textureSlot = readValue<mach_vm_address_t>(slots, VTableHeaderSize + TextureMemorySlot);
        const auto wiredSlot = readValue<mach_vm_address_t>(slots, VTableHeaderSize + WiredBudgetSlot);
        auto* populateSlot = x5000.uniqueSlot(table, populate);
        if (textureSlot != texture || wiredSlot != wired || !populateSlot) {
            publish(State::InvalidABI);
            return;
        }

        mach_vm_address_t* prepareSlots[ResourceVTableCount]{};
        size_t expectedPrepareIdx = 0, expectedFallbackIdx = 0;
        for (size_t i = 0; i < ResourceVTableCount; ++i) {
            const auto resTable = x5000.resolve(patcher, ResourceVTables[i]);
            size_t prepIdx = 0, fbIdx = 0;
            auto* prepSlot = x5000.uniqueSlot(resTable, amdPrepare, &prepIdx);
            const auto* fbSlot = x5000.uniqueSlot(resTable, amdFallback, &fbIdx);
            if (!prepSlot || !fbSlot || (i > 0 && (prepIdx != expectedPrepareIdx || fbIdx != expectedFallbackIdx))) {
                publish(State::InvalidABI);
                return;
            }
            if (i == 0) {
                expectedPrepareIdx = prepIdx;
                expectedFallbackIdx = fbIdx;
            }
            prepareSlots[i] = prepSlot;
        }

        PlacementLayout resolved{};
        if (!resolvePlacement(x5000.method(populate), x5000.method(batchPrepare), x5000.method(amdPrepare),
                              x5000.method(amdFallback), x5000.method(allocPhysical), x5000.method(totalFree),
                              acceleratorFamily.method(basePrepare), acceleratorFamily.method(baseFallback),
                              acceleratorFamily.method(getStorage), acceleratorFamily.method(matchReuse), resolved)) {
            publish(State::InvalidABI);
            return;
        }

        layout = resolved;
        wiredBudgetMethod = wired;
        acceleratorVTable = table + VTableHeaderSize;
        vidMemoryVTable = vidTable + VTableHeaderSize;
        originalPopulateConfig = reinterpret_cast<decltype(originalPopulateConfig)>(populate);
        originalResourcePrepare = reinterpret_cast<decltype(originalResourcePrepare)>(amdPrepare);
        resourceFallback = reinterpret_cast<decltype(resourceFallback)>(amdFallback);
        getStorageResource = reinterpret_cast<decltype(getStorageResource)>(getStorage);
        queryFreeVidMemory = reinterpret_cast<decltype(queryFreeVidMemory)>(totalFree);

        KernelPatcher::RouteRequest batchRoute{nullptr, batchMemoryMapPrepare, originalBatchMapPrepare};
        batchRoute.from = batchPrepare;
        if (!patcher.routeMultipleLong(x5000.id, &batchRoute, 1, x5000.address, x5000.size)) {
            patcher.clearError();
            publish(State::RouteFailed);
            return;
        }

        KernelPatcher::RouteRequest configRoute{nullptr, getDeviceConfig, originalGetConfig};
        configRoute.from = config;
        if (!patcher.routeMultipleLong(acceleratorFamily.id, &configRoute, 1, acceleratorFamily.address,
                                       acceleratorFamily.size)) {
            patcher.clearError();
            publish(State::RouteFailed);
            return;
        }

        const auto verifySlots = [&] {
            if (*populateSlot != populate) { return false; }
            for (const auto* slot : prepareSlots) {
                if (*slot != amdPrepare) { return false; }
            }
            return true;
        };
        if (!verifySlots() || MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS) {
            publish(State::RouteFailed);
            return;
        }
        const bool slotsValid = verifySlots();
        if (slotsValid) {
            *populateSlot = reinterpret_cast<mach_vm_address_t>(&populateAccelConfig);
            for (auto* slot : prepareSlots) { *slot = reinterpret_cast<mach_vm_address_t>(&prepareResource); }
        }
        MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
        if (!slotsValid) {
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
