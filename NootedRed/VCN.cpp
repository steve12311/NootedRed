// 复用原生 VCN2 引擎和客户端，修正已核实的跨驱动调用。
#include <Headers/kern_api.hpp>
#include <Headers/kern_iokit.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/clock.h>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <VCN.hpp>
#include <VCNCapabilities.hpp>
#include <VCNKernelData.hpp>
#include <VCNKernelProfiles.hpp>
#include <VCNQueueDrain.hpp>
#include <VP9Probe.hpp>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSNumber.h>

namespace
{

    static const char*      path = "/System/Library/Extensions/AMDRadeonX6000.kext/Contents/MacOS/AMDRadeonX6000";
    KernelPatcher::KextInfo x6000{"com.apple.kext.AMDRadeonX6000",  &path, 1, {true}, {},
                                  KernelPatcher::KextInfo::Unloaded};
    const char* ioAccelPath = "/System/Library/Extensions/IOAcceleratorFamily2.kext/Contents/MacOS/IOAcceleratorFamily2";
    KernelPatcher::KextInfo ioAccel{"com.apple.iokit.IOAcceleratorFamily2", &ioAccelPath, 1, {true}, {},
                                    KernelPatcher::KextInfo::Unloaded};
    bool                    requested{false}, has5000{false}, has6000{false}, hooks{false}, engineAllocated{false};
    bool                    loadAttempted{false}, loadCompleted{false};
    mach_vm_address_t       acceleratorStartOriginal{0};
    mach_vm_address_t       safeCastOriginal{0}, newSharedOriginal{0}, newClientOriginal{0}, newVideoOriginal{0};
    mach_vm_address_t       newVideo6000{0};
    mach_vm_address_t       clientStart5000{0}, clientStop5000{0}, clientStart6000{0}, clientStop6000{0};
    mach_vm_address_t       copy5000{0}, copy6000{0}, sml5000{0}, sml6000{0};
    mach_vm_address_t       signalOriginal{0};
    void                    (*notifyAccess)(void*){nullptr};
    OSMetaClass*            engineClass{nullptr};
    OSMetaClass*            sharedClass{nullptr};
    OSMetaClass*            clientClass{nullptr};
    struct Pair
    {
        const OSMetaClass* oldClass{nullptr};
        const OSMetaClass* newClass{nullptr};
    };
    Pair                  pairs[4];
    constexpr const char* classes[] = {"AMDGraphicsAccelerator", "AMDAccelVideoContext", "AMDAccelChannel",
                                       "IAMDHWChannel"};
    constexpr unsigned    lengths[] = {37, 35, 30, 28};
    UInt32                hardwareInitCount{0};
    bool                  vp9BackendReady{false};
    bool                  queueDrainRouted{false};
    void*                 queueDrainEngine{nullptr};
    VCNQueueDrain::Layout queueDrainLayout{};
    mach_vm_address_t     stopQueueOriginal{0}, replay5000{0}, wait5000{0}, wait6000Original{0}, accelLookup{0};
    size_t                replay5000Size{0};
    UInt32                waitBridgeCalls{0};
    UInt32                hardwareWorkLoopOwner{0};
    IOWorkLoop*           (*hardwareWorkLoop)(const IOService*){nullptr};
    constexpr char        StopQueueSymbol[] = "__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel";

    bool supported()
    {
        return requested && VCNCapabilities::rejection(NRed::singleton().getDeviceID(), currentKernelVersion()) == 0;
    }

    // 在加速器上发布已就绪的 VP9 解码能力。
    struct VP9ServiceSink
    {
        IOService* service;
        bool       string(const char* key, const char* value) { return service->setProperty(key, value); }
        bool       profiles(const char* key, const char* arrayKey, const UInt32* values, size_t count)
        {
            auto* array = OSArray::withCapacity(static_cast<unsigned>(count));
            auto* dict  = OSDictionary::withCapacity(1);
            bool  ok    = array && dict;
            for (size_t i = 0; ok && i < count; ++i) {
                auto* number = OSNumber::withNumber(values[i], 32);
                ok           = number && array->setObject(number);
                OSSafeReleaseNULL(number);
            }
            ok = ok && dict->setObject(arrayKey, array) && service->setProperty(key, dict);
            OSSafeReleaseNULL(array);
            OSSafeReleaseNULL(dict);
            return ok;
        }
        void remove(const char* key) { service->removeProperty(key); }
    };

    void publishVP9Probe(void* self, bool started)
    {
        VP9ServiceSink sink{static_cast<IOService*>(self)};
        bool           available;
        do {
            available         = __atomic_load_n(&vp9BackendReady, __ATOMIC_ACQUIRE);
            const auto status = VP9Probe::publish(sink, started && VCN::ready() && available);
            NRed::singleton().setProp32(VP9Probe::StatusKey, status);
        }
        while (available != __atomic_load_n(&vp9BackendReady, __ATOMIC_ACQUIRE));
    }

    bool acceleratorStart(void* self, IOService* provider)
    {
        auto  original = reinterpret_cast<bool (*)(void*, IOService*)>(acceleratorStartOriginal);
        auto* pci      = OSDynamicCast(IOPCIDevice, provider);
        if (!supported() || !pci || WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigVendorID) != 0x1002
            || WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigDeviceID) != NRed::singleton().getDeviceID())
        {
            return original(self, provider);
        }
        bool expected = false;
        if (__atomic_compare_exchange_n(&loadAttempted, &expected, true, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            // 在驱动 start 内请求可选加载，避免插件库依赖和加载回调内的递归请求。
            const auto status   = OSKextLoadKextWithIdentifier("com.apple.kext.AMDRadeonX6000");
            const bool complete = status == kOSReturnSuccess && has5000 && has6000 && hooks;
            __atomic_store_n(&loadCompleted, complete, __ATOMIC_RELEASE);
            NRed::singleton().setProp32("NRedVCNNativeLoadStatus", static_cast<UInt32>(status));
            NRed::singleton().setProp32("NRedVCNNativeLoadReady", complete);
            SYSLOG("VCN", "native load status=0x%X prepared=%u", status, complete);
        }
        const auto result = original(self, provider);
        NRed::singleton().setProp32("NRedVCNAcceleratorStarted", result);
        if (!result && !engineAllocated) { __atomic_store_n(&loadCompleted, false, __ATOMIC_RELEASE); }
        publishVP9Probe(self, result);
        return result;
    }

    template<typename T>
    bool resolve(KernelPatcher& patcher, size_t id, const char* name, T& target, mach_vm_address_t slide, size_t size)
    {
        target = reinterpret_cast<T>(patcher.solveSymbol(id, name, slide, size, true));
        patcher.clearError();
        if (!target) {
            SYSLOG("VCN", "missing symbol: %s", name);
            return false;
        }
        return true;
    }

    OSMetaClassBase* safeCast(const OSMetaClassBase* object, const OSMetaClass* target)
    {
        using Cast                             = OSMetaClassBase* (*)(const OSMetaClassBase*, const OSMetaClass*);
        auto                          original = reinterpret_cast<Cast>(safeCastOriginal);
        auto*                         result   = original(object, target);
        if (result || !object || !VCN::ready()) { return result; }
        for (const auto& pair : pairs) {
            const auto* alternative = target == pair.oldClass ? pair.newClass :
                                      target == pair.newClass ? pair.oldClass :
                                                                nullptr;
            if (!alternative) { continue; }
            result = original(object, alternative);
            if (result && result->getMetaClass()->getClassSize() >= target->getClassSize()) { return result; }
        }
        return nullptr;
    }

    bool verifyKernelABI(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size, bool old)
    {
        if (size < 16 || slide > ~mach_vm_address_t{0} - size) { return false; }
        const auto* guards = VCNKernelProfiles::guards(currentKernelVersion().major(), old);
        if (!guards) { return false; }
        static_assert(arrsize(VCNKernelData::Guards5000) == arrsize(VCNKernelData::Guards6000));
        mach_vm_address_t table{0};
        if (!resolve(patcher, id, old ? VCNKernelData::Table5000 : VCNKernelData::Table6000, table, slide, size)) {
            return false;
        }
        for (size_t i = 0; i < arrsize(VCNKernelData::Guards5000); ++i) {
            const auto& guard = guards[i];
            // __ZTV 的两个头部槽不属于对象地址点；先核对边界再读取指针和 getter。
            const auto offset = 2 * sizeof(void*) + guard.slot;
            if (offset > size - sizeof(void*) || table < slide || table - slide > size - sizeof(void*) - offset) {
                return false;
            }
            mach_vm_address_t target{0};
            memcpy(&target, reinterpret_cast<void*>(table + offset), sizeof(target));
            if (target < slide || target - slide >= size || guard.size > size - (target - slide)) { return false; }
            if (guard.target) {
                mach_vm_address_t expected{0};
                if (!resolve(patcher, id, guard.target, expected, slide, size) || target != expected) { return false; }
            }
            else if (!guard.code || !guard.size || memcmp(reinterpret_cast<void*>(target), guard.code, guard.size)) {
                return false;
            }
        }
        return true;
    }

    void* newShared()
    {
        if (VCN::allocated()) { return sharedClass->alloc(); }
        return reinterpret_cast<void* (*)()>(newSharedOriginal)();
    }
    void* newClient()
    {
        if (VCN::allocated()) { return clientClass->alloc(); }
        return reinterpret_cast<void* (*)()>(newClientOriginal)();
    }
    void* newVideo(void* self)
    {
        if (VCN::allocated()) { return reinterpret_cast<void* (*)(void*)>(newVideo6000)(self); }
        return reinterpret_cast<void* (*)(void*)>(newVideoOriginal)(self);
    }
    bool clientStart(void* self, void* provider)
    {
        auto address = VCN::allocated() ? clientStart5000 : clientStart6000;
        return reinterpret_cast<bool (*)(void*, void*)>(address)(self, provider);
    }
    void clientStop(void* self, void* provider)
    {
        auto address = VCN::allocated() ? clientStop5000 : clientStop6000;
        reinterpret_cast<void (*)(void*, void*)>(address)(self, provider);
    }
    UInt64 surfaceCopy(void* self, void* input, UInt64 size, void* event)
    {
        auto address = VCN::allocated() ? copy5000 : copy6000;
        return reinterpret_cast<UInt64 (*)(void*, void*, UInt64, void*)>(address)(self, input, size, event);
    }
    void* createSML(UInt32 configuration)
    {
        // GFX9 专用配置保留原生 GFX9 SML；其他配置使用含 VCN 描述的通用接口。
        if (VCN::ready() && (configuration & 0xFFF8FFFFU) != 0) {
            // 原生 X6000 的宽松掩码会选择 GFX10；最低位只用于选择通用构造器，不传入构造器。
            return reinterpret_cast<void* (*)(UInt32)>(sml6000)(configuration | 1U);
        }
        return reinterpret_cast<void* (*)(UInt32)>(sml5000)(configuration);
    }
    void signalWork(void* hardware)
    {
        if (VCN::allocated()) { notifyAccess(hardware); }
        else {
            reinterpret_cast<void (*)(void*)>(signalOriginal)(hardware);
        }
    }
    template<typename T>
    const T& queueField(const void* object, size_t offset)
    {
        return *reinterpret_cast<const T*>(static_cast<const UInt8*>(object) + offset);
    }

    mach_vm_address_t queueSlot(const void* object, size_t slot)
    {
        return queueField<mach_vm_address_t>(queueField<void*>(object, 0), slot);
    }

    enum class QueueDrainResult
    {
        Skipped,
        Completed,
        TimestampChanged
    };

    // 原生 stop 的调用方可能持有 accelerator 的 busy 锁，取得硬件 gate 时不能阻塞。
    struct QueueWorkLoop : IOWorkLoop
    {
        static bool tryEnter(IOWorkLoop* loop)
        {
            return (loop->*&QueueWorkLoop::tryCloseGate)();
        }
        static void leave(IOWorkLoop* loop) { (loop->*&QueueWorkLoop::openGate)(); }
    };

    struct QueueGate
    {
        IOWorkLoop* loop;
        bool        entered{false};

        bool enter() { return loop && (loop->inGate() || (entered = QueueWorkLoop::tryEnter(loop))); }
        void leave()
        {
            if (entered) { QueueWorkLoop::leave(loop); }
            entered = false;
        }
    };

    OSMetaClassBase* getQueueChannel(void* engine, IOService* accelerator, UInt32 slot)
    {
        const auto& layout = queueDrainLayout;
        auto* hw = queueField<void*>(engine, layout.channels[slot]);
        if (!hw) { return nullptr; }
        const auto getIndex = reinterpret_cast<SInt32 (*)(void*)>(queueSlot(hw, layout.getChannelIndex));
        if (!getIndex) { return nullptr; }
        const auto index = getIndex(hw);
        if (index < 0) { return nullptr; }
        const auto lookup = reinterpret_cast<OSMetaClassBase* (*)(void*, UInt32)>(accelLookup);
        auto* candidate = lookup(accelerator, static_cast<UInt32>(index));
        if (!candidate) { return nullptr; }
        const auto cast = reinterpret_cast<OSMetaClassBase* (*)(const OSMetaClassBase*, const OSMetaClass*)>(
            safeCastOriginal);
        return cast(candidate, pairs[2].oldClass);
    }

    QueueDrainResult waitForQueue(void* engine, IOService* accelerator, UInt32 channel, QueueGate& gate)
    {
        const auto& layout = queueDrainLayout;
        const auto first = channel == VCNQueueDrain::DecodeChannel ? 0U : 1U;
        if (queueField<UInt8>(engine, 0x10) != 1 || queueField<UInt32>(engine, layout.users[first]) == 0) {
            return QueueDrainResult::Skipped;
        }
        const auto end = first == 0 ? 1U : 3U;
        const auto wait = reinterpret_cast<bool (*)(void*, UInt32)>(wait5000);
        OSObject* channels[3]{};
        UInt32 submitted[3]{};
        for (auto i = first; i < end; ++i) {
            channels[i] = static_cast<OSObject*>(getQueueChannel(engine, accelerator, i));
            if (!channels[i]) { return QueueDrainResult::Skipped; }
            submitted[i] = queueField<UInt32>(channels[i], layout.submitted);
        }
        // 等待期间让硬件工作循环处理完成事件。原生调用方已持有的 gate 仍由调用方管理。
        for (auto i = first; i < end; ++i) { channels[i]->retain(); }
        gate.leave();
        auto drain = QueueDrainResult::Completed;
        for (auto i = first; i < end; ++i) {
            if (!wait(channels[i], submitted[i])) {
                drain = QueueDrainResult::Skipped;
                break;
            }
        }
        if (drain == QueueDrainResult::Completed) {
            if (!gate.enter()) { drain = QueueDrainResult::Skipped; }
            else if (engine != __atomic_load_n(&queueDrainEngine, __ATOMIC_ACQUIRE)
                     || queueField<IOService*>(engine, layout.accelerator) != accelerator
                     || !queueField<void*>(accelerator, hardwareWorkLoopOwner)
                     || hardwareWorkLoop(accelerator) != gate.loop) { drain = QueueDrainResult::Skipped; }
            else if (queueField<UInt32>(engine, layout.users[first]) == 1) {
                for (auto i = first; i < end; ++i) {
                    if (getQueueChannel(engine, accelerator, i) != channels[i]) {
                        drain = QueueDrainResult::Skipped;
                        break;
                    }
                    if (queueField<UInt32>(channels[i], layout.submitted) != submitted[i]) {
                        drain = QueueDrainResult::TimestampChanged;
                        break;
                    }
                }
            }
        }
        for (auto i = first; i < end; ++i) { channels[i]->release(); }
        return drain;
    }

    bool stopQueue(void* engine, UInt32 channel)
    {
        const auto original = reinterpret_cast<bool (*)(void*, UInt32)>(stopQueueOriginal);
        if (channel < VCNQueueDrain::DecodeChannel || channel > VCNQueueDrain::EncodeChannel + 1
            || !engine || engine != __atomic_load_n(&queueDrainEngine, __ATOMIC_ACQUIRE)) {
            return original(engine, channel);
        }
        auto* accelerator = queueField<IOService*>(engine, queueDrainLayout.accelerator);
        const auto cast = reinterpret_cast<OSMetaClassBase* (*)(const OSMetaClassBase*, const OSMetaClass*)>(
            safeCastOriginal);
        QueueGate gate{nullptr};
        if (hardwareWorkLoop && accelerator && cast(accelerator, pairs[0].oldClass)
            && queueField<void*>(accelerator, hardwareWorkLoopOwner)
            && queueSlot(accelerator, queueDrainLayout.getAccelChannel) == accelLookup) {
            gate.loop = hardwareWorkLoop(accelerator);
        }
        if (gate.loop && accelerator) {
            gate.loop->retain();
            accelerator->retain();
        }
        auto drain = gate.enter() ? waitForQueue(engine, accelerator, channel, gate) : QueueDrainResult::Skipped;
        for (unsigned retries = 0; drain == QueueDrainResult::TimestampChanged && retries < 3; ++retries) {
            drain = waitForQueue(engine, accelerator, channel, gate);
        }
        if (drain != QueueDrainResult::Completed) { gate.leave(); }
        const auto result = original(engine, channel);
        gate.leave();
        if (gate.loop && accelerator) {
            gate.loop->release();
            accelerator->release();
        }
        return result;
    }

    void prepareQueueDrain5000(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        resolve(patcher, id, "__ZN30AMDRadeonX5000_AMDAccelChannel16waitForTimestampEj", wait5000, slide, size);
        if (wait5000 < slide || wait5000 - slide >= size) { wait5000 = 0; }
        if (resolve(patcher, id, "__ZN30AMDRadeonX5000_AMDAccelChannel22resetHardwareAndReplayEv", replay5000, slide, size)
            && replay5000 >= slide && replay5000 - slide < size) {
            const auto available = size - (replay5000 - slide);
            replay5000Size = available < 0x280 ? available : 0x280;
        }
    }

    void prepareQueueDrainWorkLoop(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        constexpr UInt8 loadOwner[] = {0x55, 0x48, 0x89, 0xE5, 0x48, 0x8B, 0x87};
        constexpr UInt8 loadLoop[] = {0x48, 0x8B, 0x40, 0x58, 0x5D, 0xC3};
        constexpr size_t GetterSize = sizeof(loadOwner) + sizeof(UInt32) + sizeof(loadLoop);
        mach_vm_address_t getter{0};
        if (size < GetterSize
            || !resolve(patcher, id, "__ZNK22IOGraphicsAccelerator219getHardwareWorkLoopEv", getter, slide, size)
            || getter < slide || getter - slide > size - GetterSize) { return; }
        const auto* code = reinterpret_cast<const UInt8*>(getter);
        const auto owner = VCNQueueDrain::read32(code + sizeof(loadOwner));
        if (memcmp(code, loadOwner, sizeof(loadOwner)) || memcmp(code + GetterSize - sizeof(loadLoop), loadLoop,
                                                               sizeof(loadLoop))
            || owner < sizeof(void*) || owner > 0xFFF8 || owner % sizeof(void*)) { return; }
        hardwareWorkLoopOwner = owner;
        hardwareWorkLoop = reinterpret_cast<decltype(hardwareWorkLoop)>(getter);
    }

    bool installQueueDrain(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        constexpr size_t StopSize = 0x100, SuspendSize = 0x1CA, LookupSlot = 0x1A0;
        mach_vm_address_t stop{0}, suspend{0}, wait6000{0}, acceleratorTable{0};
        if (!hardwareWorkLoop || !wait5000 || !replay5000Size || size < SuspendSize) {
            return false;
        }
        if (!resolve(patcher, id, StopQueueSymbol, stop, slide, size)
            || !resolve(patcher, id, "__ZN29AMDRadeonX6000_AMDVCNHWEngine21setSuspendResumeStateEb", suspend, slide, size)
            || !resolve(patcher, id, "__ZN30AMDRadeonX6000_AMDAccelChannel16waitForTimestampEj", wait6000, slide, size)
            || !resolve(patcher, id, "__ZTV42AMDRadeonX6000_AMDGFX10GraphicsAccelerator", acceleratorTable, slide, size)
            || stop < slide || stop - slide > size - StopSize
            || suspend < slide || suspend - slide > size - SuspendSize
            || acceleratorTable < slide || acceleratorTable - slide > size - LookupSlot - 3 * sizeof(void*)) {
            return false;
        }
        VCNQueueDrain::Layout layout{};
        const auto* wait = reinterpret_cast<const UInt8*>(wait6000);
        if (!VCNQueueDrain::readStop(reinterpret_cast<const UInt8*>(stop), StopSize, layout)
            || !VCNQueueDrain::readSuspend(reinterpret_cast<const UInt8*>(suspend), SuspendSize, wait, layout)
            || !VCNQueueDrain::readsSubmittedStamp(reinterpret_cast<const UInt8*>(replay5000), replay5000Size,
                                                  reinterpret_cast<const UInt8*>(wait5000), layout.submitted)) {
            return false;
        }
        queueDrainLayout = layout;
        accelLookup = queueField<mach_vm_address_t>(reinterpret_cast<const void*>(acceleratorTable),
                                                   2 * sizeof(void*) + LookupSlot);
        if (!accelLookup) { return false; }
        KernelPatcher::RouteRequest route{StopQueueSymbol, stopQueue, stopQueueOriginal};
        const auto installed = patcher.routeMultiple(id, &route, 1, slide, size);
        patcher.clearError();
        return installed;
    }

    // X6000 的 setSuspendResumeState 与 submitCPMsg 会直接调用 X6000::AMDAccelChannel::waitForTimestamp，
    // 但该函数中存在 6 处相对 X5000 AMDGFX9Hardware 错位的虚表调用（如 +0x3B0 误调 getASICHangState 导致空指针崩溃）。
    // 将桥接后的 X5000 通道转发回原生 X5000::waitForTimestamp，其余 X6000 设备保持原路径。
    bool waitForTimestampBridge(void* self, UInt32 stamp)
    {
        if (VCN::allocated() && wait5000 && self && safeCastOriginal && pairs[2].oldClass) {
            const auto cast = reinterpret_cast<OSMetaClassBase* (*)(const OSMetaClassBase*, const OSMetaClass*)>(
                safeCastOriginal);
            if (cast(static_cast<const OSMetaClassBase*>(self), pairs[2].oldClass)) {
                const auto calls = __atomic_add_fetch(&waitBridgeCalls, 1U, __ATOMIC_RELAXED);
                NRed::singleton().setProp32("NRedVCNWaitBridgeCalls", calls);
                return reinterpret_cast<bool (*)(void*, UInt32)>(wait5000)(self, stamp);
            }
        }
        return reinterpret_cast<bool (*)(void*, UInt32)>(wait6000Original)(self, stamp);
    }

    bool installWaitForTimestampBridge(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        if (!wait5000) { return false; }
        KernelPatcher::RouteRequest route{
            "__ZN30AMDRadeonX6000_AMDAccelChannel16waitForTimestampEj",
            waitForTimestampBridge,
            wait6000Original,
        };
        const auto installed = patcher.routeMultiple(id, &route, 1, slide, size);
        patcher.clearError();
        return installed;
    }

    bool queueDrainLayoutFits()
    {
        const auto engineSize = engineClass->getClassSize();
        return queueDrainLayout.accelerator + sizeof(void*) <= engineSize
            && queueDrainLayout.channels[2] + sizeof(void*) <= engineSize
            && queueDrainLayout.users[1] + sizeof(UInt32) <= engineSize
            && hardwareWorkLoopOwner + sizeof(void*) <= pairs[0].oldClass->getClassSize()
            && queueDrainLayout.submitted + sizeof(UInt32) <= pairs[2].oldClass->getClassSize();
    }

    constexpr UInt32 MinOnMs = 50;
    constexpr UInt64 NsPerMs = 1000000;
    constexpr size_t FreeSlot = 0x90, InitSlot = 0x2D0, ReleaseSlot = 0x2D8;
    constexpr UInt8 StopReleaseCall[] = {0xFF, 0x90, 0xD8, 0x02, 0, 0};
    using HardwareAction = bool (*)(void*, UInt32);
    HardwareAction initHardwareOriginal{nullptr}, releaseHardwareOriginal{nullptr};
    void (*freeEngineOriginal)(void*){nullptr};
    using ThreadCheck = boolean_t (*)();
    ThreadCheck interruptsEnabled{nullptr}, onInterrupt{nullptr}, preemptionEnabled{nullptr};
    mach_vm_address_t engineVtable{0}, stopQueueStart{0}, stopQueueEnd{0};
    void* bridgedEngine{nullptr};
    UInt64 lastHardwareInit{0};
    UInt32 minOnDelays{0};

    UInt64 nowNs()
    {
        UInt64 ns{0};
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns;
    }

    void bindEngine(void* engine)
    {
        if (!engine || !engineVtable || *static_cast<const mach_vm_address_t*>(engine) != engineVtable) { return; }
        void* empty{nullptr};
        __atomic_compare_exchange_n(&bridgedEngine, &empty, engine, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }

    void freeEngine(void* self)
    {
        if (self == __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&lastHardwareInit, 0, __ATOMIC_RELAXED);
            __atomic_store_n(&bridgedEngine, nullptr, __ATOMIC_RELEASE);
        }
        freeEngineOriginal(self);
    }

    bool initHardware(void* self, UInt32 channel)
    {
        const auto result = initHardwareOriginal(self, channel);
        if (self != __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE)) { return result; }
        if (result && releaseHardwareOriginal) {
            const auto stamp = nowNs();
            auto previous = __atomic_load_n(&lastHardwareInit, __ATOMIC_RELAXED);
            while (previous < stamp
                   && !__atomic_compare_exchange_n(&lastHardwareInit, &previous, stamp, true,
                                                   __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
        }
        NRed::singleton().setProp32("NRedVCNLastHardwareInit", result);
        const auto count = __atomic_fetch_add(&hardwareInitCount, 1U, __ATOMIC_RELAXED);
        if (count < 16) { SYSLOG("VCN", "initHardware channel=%u result=%u", channel, result); }
        return result;
    }

    bool stopQueueRelease(mach_vm_address_t caller, mach_vm_address_t start, mach_vm_address_t end)
    {
        return caller >= start && caller - start >= sizeof(StopReleaseCall) && caller < end
            && !memcmp(reinterpret_cast<const void*>(caller - sizeof(StopReleaseCall)), StopReleaseCall,
                       sizeof(StopReleaseCall));
    }

    bool waitForMinOn(void* self, UInt32 channel, mach_vm_address_t caller)
    {
        // 原生系统休眠路径也会直接调用 releaseHardware。只在常规 stopQueue 路径等待。
        if (channel < 8 || channel > 10 || self != __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE)
            || !stopQueueRelease(caller, stopQueueStart, stopQueueEnd)
            || !interruptsEnabled() || onInterrupt() || !preemptionEnabled()) { return false; }

        bool delayed{false};
        for (;;) {
            const auto lastInit = __atomic_load_n(&lastHardwareInit, __ATOMIC_ACQUIRE);
            const auto now = nowNs();
            if (!lastInit || now < lastInit || now - lastInit >= MinOnMs * NsPerMs) { return delayed; }
            IOSleep(static_cast<UInt32>((MinOnMs * NsPerMs - (now - lastInit) + NsPerMs - 1) / NsPerMs));
            delayed = true;
        }
    }

    bool releaseHardware(void* self, UInt32 channel)
    {
        const auto caller = reinterpret_cast<mach_vm_address_t>(__builtin_return_address(0));
        const auto delayed = waitForMinOn(self, channel, caller);
        const auto result = releaseHardwareOriginal(self, channel);
        if (delayed) {
            const auto count = __atomic_add_fetch(&minOnDelays, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNMinOnDelays", count);
        }
        return result;
    }

    UInt32 installMinOnTime(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size, bool disabled)
    {
        constexpr char Table[] = "__ZTV30AMDRadeonX6000_AMDVCN2HWEngine";
        constexpr char Free[] = "__ZN30AMDRadeonX6000_AMDVCN2HWEngine4freeEv";
        constexpr char Init[] = "__ZN30AMDRadeonX6000_AMDVCN2HWEngine12initHardwareE21eAMDAccelVideoChannel";
        constexpr char Release[] = "__ZN30AMDRadeonX6000_AMDVCN2HWEngine15releaseHardwareE21eAMDAccelVideoChannel";
        constexpr char Stop[] = "__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel";
        constexpr char Suspend[] = "__ZN29AMDRadeonX6000_AMDVCNHWEngine21setSuspendResumeStateEb";
        constexpr size_t TableHeader = 2 * sizeof(mach_vm_address_t);
        constexpr size_t TableSize = TableHeader + ReleaseSlot + sizeof(mach_vm_address_t);
        constexpr size_t DecodeReleaseReturn = 0x36;
        const UInt32 fallback = disabled ? 0 : ~UInt32{0};

        mach_vm_address_t table{0}, free{0}, init{0}, release{0}, stop{0}, suspend{0};
        if (size < TableSize || slide > ~mach_vm_address_t{0} - size
            || !resolve(patcher, id, Table, table, slide, size)
            || table < slide || table - slide > size - TableSize || table % sizeof(mach_vm_address_t)
            || !resolve(patcher, id, Free, free, slide, size) || !resolve(patcher, id, Init, init, slide, size)) {
            return fallback;
        }

        // 直接核对原生虚表槽。`initHardware` 和 `releaseHardware` 的入口都含相对跳转。
        const auto vt = table + TableHeader;
        auto& freeSlot = *reinterpret_cast<mach_vm_address_t*>(vt + FreeSlot);
        auto& initSlot = *reinterpret_cast<mach_vm_address_t*>(vt + InitSlot);
        auto& releaseSlot = *reinterpret_cast<mach_vm_address_t*>(vt + ReleaseSlot);
        if (freeSlot != free || initSlot != init) { return fallback; }

        bool enable = !disabled && resolve(patcher, id, Release, release, slide, size) && releaseSlot == release
            && resolve(patcher, id, Stop, stop, slide, size) && resolve(patcher, id, Suspend, suspend, slide, size)
            && suspend > stop && suspend - stop > DecodeReleaseReturn && suspend - stop <= 0x200
            && stopQueueRelease(stop + DecodeReleaseReturn, stop, suspend);
        if (enable) {
            const auto resolveCheck = [&patcher](const char* symbol) {
                const auto check = reinterpret_cast<ThreadCheck>(patcher.solveSymbol(KernelPatcher::KernelID, symbol));
                patcher.clearError();
                return check;
            };
            interruptsEnabled = resolveCheck("_ml_get_interrupts_enabled");
            onInterrupt = resolveCheck("_ml_at_interrupt_context");
            preemptionEnabled = resolveCheck("_preemption_enabled");
            enable = interruptsEnabled && onInterrupt && preemptionEnabled;
        }

        if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS) { return fallback; }
        // 写入前再次核对槽位，以免覆盖其他补丁。
        if (freeSlot != free || initSlot != init || (enable && releaseSlot != release)) {
            MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
            return fallback;
        }
        freeEngineOriginal = reinterpret_cast<decltype(freeEngineOriginal)>(free);
        initHardwareOriginal = reinterpret_cast<HardwareAction>(init);
        freeSlot = reinterpret_cast<mach_vm_address_t>(freeEngine);
        initSlot = reinterpret_cast<mach_vm_address_t>(initHardware);
        if (enable) {
            stopQueueStart = stop;
            stopQueueEnd = suspend;
            releaseHardwareOriginal = reinterpret_cast<HardwareAction>(release);
            releaseSlot = reinterpret_cast<mach_vm_address_t>(releaseHardware);
        }
        MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
        engineVtable = vt;
        return enable ? MinOnMs : fallback;
    }

    bool install(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        if (size < 6 || slide > ~mach_vm_address_t{0} - size) { return false; }
        size_t      patchCount{0};
        const auto* patches = VCNKernelProfiles::patches(currentKernelVersion().major(), patchCount);
        if (!patches || patchCount == 0 || patchCount > 32) { return false; }
        mach_vm_address_t addresses[32]{};
        mach_vm_address_t signal{0};
        if (!resolve(patcher, id, "__ZN26AMDRadeonX6000_AMDHardware22signalGPUWorkSubmittedEv", signal, slide, size)) {
            return false;
        }
        for (size_t i = 0; i < patchCount; ++i) {
            const auto&       patch = patches[i];
            mach_vm_address_t function{0};
            if (!resolve(patcher, id, patch.symbol, function, slide, size)) { return false; }
            addresses[i] = function + patch.offset;
            if (patch.newSlot == 0) {
                const auto next = addresses[i] + 5;
                if (next < addresses[i]
                    || (signal >= next ? signal - next > 0x7FFFFFFFULL : next - signal > 0x80000000ULL))
                {
                    return false;
                }
            }
            if (function > ~mach_vm_address_t{0} - patch.offset || addresses[i] < slide
                || addresses[i] > slide + size - sizeof(patch.original)
                || memcmp(reinterpret_cast<void*>(addresses[i]), patch.original, sizeof(patch.original)))
            {
                SYSLOG("VCN", "kernel code mismatch: %s+0x%X", patch.symbol, patch.offset);
                return false;
            }
        }
        if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS) { return false; }
        for (size_t i = 0; i < patchCount; ++i) {
            const auto& patch = patches[i];
            UInt8       replacement[6];
            memcpy(replacement, patch.original, sizeof(replacement));
            if (patch.newSlot) { memcpy(replacement + 2, &patch.newSlot, sizeof(patch.newSlot)); }
            else {
                const auto displacement = static_cast<SInt32>(signal - addresses[i] - 5);
                replacement[0]          = 0xE8;
                memcpy(replacement + 1, &displacement, sizeof(displacement));
                replacement[5] = 0x90;
            }
            memcpy(reinterpret_cast<void*>(addresses[i]), replacement, sizeof(replacement));
        }
        MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
        KernelPatcher::RouteRequest routes[] = {
            {"__ZN26AMDRadeonX6000_AMDHardware22signalGPUWorkSubmittedEv", signalWork, signalOriginal},
            {"__ZN39AMDRadeonX6000_AMDAccelSharedUserClient5startEP9IOService", clientStart, clientStart6000},
            {"__ZN39AMDRadeonX6000_AMDAccelSharedUserClient4stopEP9IOService", clientStop, clientStop6000},
            {"__ZN29AMDRadeonX6000_AMDAccelShared11SurfaceCopyEPjyP12IOAccelEvent", surfaceCopy, copy6000},
        };
        if (!patcher.routeMultiple(id, routes, arrsize(routes), slide, size)) {
            patcher.clearError();
            if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) == KERN_SUCCESS) {
                for (size_t i = 0; i < patchCount; ++i) {
                    memcpy(reinterpret_cast<void*>(addresses[i]), patches[i].original, 6);
                }
                MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
            }
            return false;
        }
        return true;
    }

    // VCN Reset 恢复、VCN2 仅 Fence 重放修复与 MMHUB 诊断探针。
    // 根因 1：原生 X6000 的 `AMDVCN2DecChannel` / `AMDVCN2EncChannel`（含 `EncLLQ`）在
    // `commitIndirectCommandBuffer` 中存在双缺陷：`flags & 0x2`（`SKIP_IB`，即 TDR 跳过罪魁任务 IB 的
    // 仅 fence 重放）会直接返回而不提交任何帧；即使无此标志，`ibSize == 0` 也会跳过 fence 补丁，导致硬件
    // 时间戳永远无法推进，引发约 7 秒一次的无限 GPU Reset 循环并最终拖死 WindowServer。
    // 根因 2：原生 X5000 缺少 VCN 页错误通知路径，X5000HWLibs `_vcn_queue_reset` 经 TDR 分支调用
    // `_vcn_stop_queue`（停用队列并在无其他活跃队列时关闭 VCN 引擎）后直接返回成功，既不重新拉起队列/引擎，
    // 也不重新使能时间戳中断；而且只要存在其他活跃 VCN 队列（例如 `VCN0Dec` 挂死时编码端已开启，或单独
    // 编码挂死时 `startQueue` 同时拉起了 `VCN0Enc` 与 `VCN0EncLLQ` 两个队列），单队列 `_vcn_stop_queue`
    // 无法让 `active_queue_count` 归零，导致 `_engine_uninitialize` / `_engine_initialize` 根本不会执行，
    // VCN2 硬件/固件持续卡死并重复 ~7 秒 Reset 直至拖死 WindowServer。
    // 这里：
    // 1) 在 `AMDVCN2HWEngine::reset` 中采集 MMHUB 故障，按原生队列引用计数对挂死环及同引擎全部活跃伴随环
    //    执行 `_vcn_queue_reset`（合并 `outMask` 使 X5000 同步重置并重放所有受影响通道），让 HWLibs
    //    `active_queue_count` 真正归零并触发 `_engine_uninitialize`（TDR 标志 `0x10` 跳过空等直接硬复位），
    //    清除 MMHUB 故障后再按原生 `initHardware`（`_vcn_start_queue` -> `_engine_initialize`）逐环拉起，
    //    并通过 `enableTimestampInterrupt` 重新使能时间戳中断；
    // 2) 在 VCN2 Dec/Enc/EncLLQ 虚表的 `commitIndirectCommandBuffer` 槽拦截 `flags & 2` 或 `ibSize == 0`
    //    的仅 fence 重放帧，用模板尾部原生 NOP 覆盖 IB 槽、通过 IPI 修补 fence 时间戳后提交硬件；
    // 3) 修复 `AMDRadeonX5000` 对 `MMHUB` 省略 `VM_INVALIDATE_ENGx_REQ` 写后回读屏障的问题：
    //    实机验证表明 `MMHUB` 的 `ENG5_ACK`（MMIO）与 `ENG6_ACK`（SDMA0）在刷新完成后会锁存保持为 `1`，
    //    仅在下一次 `REQ` 写入送达后清零；苹果驱动在 `GFXHUB` 的 MMIO/SDMA0 路径都插了 `REQ` 回读屏障，
    //    却在 `MMHUB` 路径跳过了回读（SDMA0 甚至填了 `SDMA_OP_NOP`），导致同一 VMID 复用时可能提前吃到旧 `1`
    //    放行 VCN2 并触发 `VALID + NACK` 页错误。这里对 MMIO 与 SDMA0 模板双双补齐与 `GFXHUB` 同款的 `REQ` 回读。
    struct VMFaultInfo
    {
        UInt64 gpuAddr{0};
        UInt32 vmid{0};
        UInt8  rw{0};
        UInt8  pad[3]{};
        UInt32 clientId{0};
        UInt32 rawStatus{0};
    };
    static_assert(sizeof(VMFaultInfo) == 0x18);
    static_assert(__builtin_offsetof(VMFaultInfo, vmid) == 0x8);
    static_assert(__builtin_offsetof(VMFaultInfo, rw) == 0xC);
    static_assert(__builtin_offsetof(VMFaultInfo, clientId) == 0x10);
    static_assert(__builtin_offsetof(VMFaultInfo, rawStatus) == 0x14);

    constexpr UInt32 MMHubType                    = 1;
    constexpr UInt32 MaxVCNResetRings             = 3;
    constexpr UInt32 MaxVCNQueueType              = 2;
    constexpr size_t ResetSlot                    = 0x1E8;
    constexpr size_t EnableTimestampInterruptSlot = 0x2A8;
    constexpr size_t CommitIndirectBufferSlot     = 0x2F8;
    constexpr size_t ResetHardwareOffset          = 0x18;
    constexpr size_t ResetRingBase                = 0x50;
    constexpr size_t ResetQueueTypeBase           = 0x1A0;
    constexpr size_t ResetQueueStride             = 0x8;
    constexpr size_t EngineEnabledOffset          = 0x10;
    constexpr size_t VmmGetterSlot                = 0x2E8;
    constexpr size_t SdmaInitVMInvSlot            = 0x370;
    constexpr size_t SdmaGfxReadbackOffset        = 0x440;
    constexpr size_t SdmaMMHubReqWriteHdrOffset   = 0x634;
    constexpr size_t SdmaMMHubReqRegOffset        = 0x638;
    constexpr size_t SdmaMMHubReadbackOffset      = 0x640;
    constexpr size_t SdmaMMHubAckPollHdrOffset    = 0x658;
    constexpr size_t SdmaReadbackBytes            = 24;
    constexpr size_t InvReadbackCheckOffset       = 0xD6;
    constexpr size_t InvReadbackJneOffset         = 0xDD;
    constexpr size_t InvReadbackVerifyWindow      = 0xEE;
    constexpr size_t SdmaInitCheck1Offset         = 0x294;
    constexpr size_t SdmaInitCheck2Offset         = 0x449;
    constexpr size_t SdmaInitVerifyWindow         = 0x45B;

    constexpr size_t SubmitFlagsOffset            = 0x0;
    constexpr size_t SubmitTimestampOffset        = 0x18;
    constexpr size_t SubmitIBSizeOffset           = 0x4C;
    constexpr UInt32 SubmitFlagSkipIB             = 0x2;
    constexpr UInt32 SubmitFlagReplay             = 0x20;
    constexpr UInt64 GroupReplayWindowNs          = 5000000000ULL;
    constexpr size_t ReplayBuffersFlag20Offset    = 0x17C;
    constexpr size_t ReplayBuffersFlag02Offset    = 0x275;
    constexpr size_t ReplayBuffersVerifyWindow    = 0x280;
    constexpr size_t ChannelInstOffset            = 0x138;
    constexpr size_t ChannelIpiOffset             = 0x140;
    constexpr size_t ChannelQueueTypeOffset       = 0x150;
    constexpr size_t ChannelTemplateOffset        = 0x158;
    constexpr size_t IpiGetCmdInfoSlot            = 0x90;
    constexpr size_t IpiBuildCmdSlot              = 0x98;
    constexpr size_t IpiSubmitFrameSlot           = 0xA0;

    constexpr size_t DecFrameSize                 = 0x100;
    constexpr size_t DecIBOffset                  = 0x10;
    constexpr size_t DecIBSize                    = 0x38;
    constexpr size_t DecFenceOffset               = 0x48;
    constexpr size_t DecNopSrcOffset              = 0x78;
    constexpr UInt32 DecFenceCmd                  = 0x2;

    constexpr size_t EncFrameSize                 = 0x80;
    constexpr size_t EncIBOffset                  = 0x00;
    constexpr size_t EncIBSize                    = 0x14;
    constexpr size_t EncFenceOffset               = 0x14;
    constexpr size_t EncNopSrcOffset              = 0x2C;
    constexpr UInt32 EncFenceCmd                  = 0x15;

    using ResetEngineAction          = bool (*)(void*, UInt32, UInt32*);
    using EnableTimestampInterruptFn = bool (*)(void*);
    using CommitIndirectBufferFn     = UInt32 (*)(void*, void*);
    using IpiGetCmdInfoFn            = UInt32 (*)(void*, UInt32, UInt32, UInt32, UInt32*);
    using IpiBuildCmdFn              = UInt32 (*)(void*, UInt32, UInt32, const void*, void*);
    using IpiSubmitFrameFn           = UInt32 (*)(void*, UInt32, UInt32, void*);
    using GetVMFaultInfoFn           = bool (*)(void*, UInt32, VMFaultInfo*);
    using ClearVMFaultFn             = void (*)(void*, UInt32);
    using GetContextForVMIDFn        = void* (*)(void*, UInt32, UInt32);
    using InitSDMAVMInvFrameFn       = void (*)(void*);

    ResetEngineAction          resetEngineOriginal{nullptr};
    EnableTimestampInterruptFn enableTimestampInterruptOriginal{nullptr};
    CommitIndirectBufferFn     commitDecOriginal{nullptr};
    CommitIndirectBufferFn     commitEncOriginal{nullptr};
    InitSDMAVMInvFrameFn       initSDMAVMInvFrameOriginal{nullptr};
    GetVMFaultInfoFn           getVMFaultInfo5000{nullptr};
    ClearVMFaultFn             clearVMFault5000{nullptr};
    GetContextForVMIDFn        getContextForVMID5000{nullptr};
    bool                       vmmGetterVerified{false};
    UInt32                     mmhubReadbackFix{0};
    UInt32                     resetDecUsersOffset{0}, resetEncUsersOffset{0};
    bool                       resetUsersVerified{false};
    bool                       resetGroupReady{false};
    bool                       replayFlagVerified{false};
    UInt64                     groupReplayUntilNs{0};
    UInt32                     vcnResetCount{0}, vcnResetRestarted{0}, vcnResetFailed{0}, vcnResetIrqFailed{0};
    UInt32                     vcnResetGroupCount{0};
    UInt32                     vcnFaultCount{0}, vcnFaultCleared{0};
    UInt32                     vcnFenceReplayCount{0}, vcnFenceReplayDec{0}, vcnFenceReplayEnc{0};
    UInt32                     vcnGroupReplaySkipped{0}, vcnFenceReplayFail{0};

    void recordHardwareInitStamp()
    {
        const auto stamp = nowNs();
        auto previous = __atomic_load_n(&lastHardwareInit, __ATOMIC_RELAXED);
        while (previous < stamp
               && !__atomic_compare_exchange_n(&lastHardwareInit, &previous, stamp, true,
                                               __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
    }

    // 启动期补丁：在原生 AMDGFX9SDMAChannel::initializeVMInvalidateFrame 构造完 GFXHUB/MMHUB 模板后，
    // 将 MMHUB 模板中原本填成 6-DWORD SDMA_OP_NOP 的槽位替换为与 GFXHUB 同款的 ENG6_REQ 回读 POLL_REGMEM。
    void initSDMAVMInvalidateFrame(void* self)
    {
        initSDMAVMInvFrameOriginal(self);
        if (!self) { return; }

        auto*      bytes       = static_cast<UInt8*>(self);
        const auto gfxHdr      = queueField<UInt32>(self, SdmaGfxReadbackOffset);
        const auto mmReqWrHdr  = queueField<UInt32>(self, SdmaMMHubReqWriteHdrOffset);
        const auto mmReqReg    = queueField<UInt32>(self, SdmaMMHubReqRegOffset) & 0x3FFFFU;
        const auto mmNopHdr    = queueField<UInt32>(self, SdmaMMHubReadbackOffset);
        const auto mmAckPolHdr = queueField<UInt32>(self, SdmaMMHubAckPollHdrOffset);

        if ((gfxHdr & 0xFFU) != 0x08U || (mmReqWrHdr & 0xF00000FFU) != 0xF000000EU || mmReqReg == 0
            || (mmNopHdr & 0x3FFF00FFU) != 0x00050000U || (mmAckPolHdr & 0xF00000FFU) != 0x30000008U)
        {
            SYSLOG("VCN", "mmhub sdma readback template mismatch: gfx=0x%X wr=0x%X reg=0x%X nop=0x%X ack=0x%X",
                   gfxHdr, mmReqWrHdr, mmReqReg, mmNopHdr, mmAckPolHdr);
            return;
        }

        memcpy(bytes + SdmaMMHubReadbackOffset, bytes + SdmaGfxReadbackOffset, SdmaReadbackBytes);
        const UInt32 reqByteAddr = mmReqReg << 2;
        memcpy(bytes + SdmaMMHubReadbackOffset + sizeof(UInt32), &reqByteAddr, sizeof(reqByteAddr));
        const auto flags = __atomic_or_fetch(&mmhubReadbackFix, 2U, __ATOMIC_RELEASE);
        NRed::singleton().setProp32("NRedMMHubReadbackFix", flags);
        SYSLOG("VCN", "mmhub sdma readback barrier enabled reqReg=0x%X (flags=%u)", mmReqReg, flags);
    }

    bool resetEngine(void* self, UInt32 ringType, UInt32* outMask)
    {
        if (!self || self != __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE) || ringType >= MaxVCNResetRings) {
            return resetEngineOriginal(self, ringType, outMask);
        }
        const auto queueType = queueField<UInt32>(self, ResetQueueTypeBase + static_cast<size_t>(ringType) * ResetQueueStride);
        const auto* ring     = queueField<void*>(self, ResetRingBase + static_cast<size_t>(ringType) * sizeof(void*));
        if (queueType > MaxVCNQueueType || !ring) {
            return resetEngineOriginal(self, ringType, outMask);
        }

        const auto  resets = __atomic_add_fetch(&vcnResetCount, 1U, __ATOMIC_RELAXED);
        void*       vmm{nullptr};
        bool        hasFault{false};
        VMFaultInfo fault{};
        bool        hasContext{false};

        if (vmmGetterVerified && getVMFaultInfo5000) {
            if (auto* hw = queueField<void*>(self, ResetHardwareOffset)) {
                if (const auto getVmm = reinterpret_cast<void* (*)(void*)>(queueSlot(hw, VmmGetterSlot))) {
                    vmm = getVmm(hw);
                }
            }
            if (vmm) {
                hasFault = getVMFaultInfo5000(vmm, MMHubType, &fault);
                if (hasFault) {
                    const auto faults = __atomic_add_fetch(&vcnFaultCount, 1U, __ATOMIC_RELAXED);
                    if (getContextForVMID5000 && fault.vmid < 16U) {
                        hasContext = getContextForVMID5000(vmm, fault.vmid, MMHubType) != nullptr;
                    }
                    NRed::singleton().setProp32("NRedVCNFaultCount", faults);
                    NRed::singleton().setProp32("NRedVCNFaultClient", fault.clientId);
                    NRed::singleton().setProp32("NRedVCNFaultVMID", fault.vmid);
                    NRed::singleton().setProp32("NRedVCNFaultRW", fault.rw);
                    NRed::singleton().setProp32("NRedVCNFaultStatus", fault.rawStatus);
                    NRed::singleton().setProp32("NRedVCNFaultAddrLow", static_cast<UInt32>(fault.gpuAddr));
                    NRed::singleton().setProp32("NRedVCNFaultAddrHigh", static_cast<UInt32>(fault.gpuAddr >> 32));
                    NRed::singleton().setProp32("NRedVCNFaultHasContext", hasContext ? 1U : 0U);
                    SYSLOG("VCN",
                           "reset#%u ring=%u q=%u mmhub fault addr=0x%llX vmid=%u rw=%u client=%u status=0x%X ctx=%u",
                           resets, ringType, queueType, fault.gpuAddr, fault.vmid, fault.rw, fault.clientId,
                           fault.rawStatus, hasContext ? 1U : 0U);
                }
            }
        }

        // 先走原生 TDR 停用流程（`_vcn_stop_queue`）：连同挂死环与同引擎其他活跃伴随环一起停用，
        // 使 HWLibs `active_queue_count` 归零并真正执行 `_engine_uninitialize`，再清 MMHUB 故障并逐环重启。
        bool   stopped[MaxVCNResetRings]{};
        UInt32 stoppedQueue[MaxVCNResetRings]{};
        UInt32 combinedMask{0};
        UInt32 primaryMask{0};
        auto   result = resetEngineOriginal(self, ringType, &primaryMask);
        if (result && primaryMask != 0) {
            stopped[ringType]      = true;
            stoppedQueue[ringType] = queueType;
            combinedMask          |= primaryMask;
        }

        UInt32     groupStopped{stopped[ringType] ? 1U : 0U};
        UInt32     decUsers{0}, encUsers{0};
        const bool engineEnabled = queueField<UInt8>(self, EngineEnabledOffset) == 1;
        if (result && primaryMask != 0 && engineEnabled && __atomic_load_n(&resetGroupReady, __ATOMIC_ACQUIRE)) {
            decUsers = queueField<UInt32>(self, resetDecUsersOffset);
            encUsers = queueField<UInt32>(self, resetEncUsersOffset);
            for (UInt32 r = 0; r < MaxVCNResetRings; ++r) {
                if (r == ringType) { continue; }
                const auto  otherQueue = queueField<UInt32>(self, ResetQueueTypeBase + static_cast<size_t>(r) * ResetQueueStride);
                const auto* otherRing  = queueField<void*>(self, ResetRingBase + static_cast<size_t>(r) * sizeof(void*));
                if (otherQueue > MaxVCNQueueType || !otherRing) { continue; }
                const bool otherActive = (otherQueue == 0) ? (decUsers != 0) : (encUsers != 0);
                if (!otherActive) { continue; }
                UInt32 subMask{0};
                if (resetEngineOriginal(self, r, &subMask) && subMask != 0) {
                    stopped[r]      = true;
                    stoppedQueue[r] = otherQueue;
                    combinedMask   |= subMask;
                    ++groupStopped;
                }
                else {
                    SYSLOG("VCN", "reset#%u companion stop FAILED ring=%u q=%u", resets, r, otherQueue);
                }
            }
        }

        if (hasFault && vmm && clearVMFault5000) {
            clearVMFault5000(vmm, MMHubType);
            const auto cleared = __atomic_add_fetch(&vcnFaultCleared, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNFaultCleared", cleared);
        }

        if (result && combinedMask != 0 && initHardwareOriginal) {
            bool   restartedAll{true};
            UInt32 restartedCount{0};
            for (UInt32 r = 0; r < MaxVCNResetRings; ++r) {
                if (!stopped[r]) { continue; }
                if (initHardwareOriginal(self, stoppedQueue[r] + VCNQueueDrain::DecodeChannel)) {
                    ++restartedCount;
                }
                else {
                    restartedAll = false;
                    SYSLOG("VCN", "reset#%u restart FAILED ring=%u q=%u", resets, r, stoppedQueue[r]);
                }
            }
            if (restartedAll && restartedCount == groupStopped) {
                recordHardwareInitStamp();
                const auto irqOk = enableTimestampInterruptOriginal ? enableTimestampInterruptOriginal(self) : true;
                if (!irqOk) {
                    const auto irqFails = __atomic_add_fetch(&vcnResetIrqFailed, 1U, __ATOMIC_RELAXED);
                    NRed::singleton().setProp32("NRedVCNResetIrqFailed", irqFails);
                }
                const auto okCount = __atomic_add_fetch(&vcnResetRestarted, 1U, __ATOMIC_RELAXED);
                NRed::singleton().setProp32("NRedVCNResetRestarted", okCount);
                if (groupStopped > 1U) {
                    const auto grpCount = __atomic_add_fetch(&vcnResetGroupCount, 1U, __ATOMIC_RELAXED);
                    NRed::singleton().setProp32("NRedVCNResetGroupCount", grpCount);
                    __atomic_store_n(&groupReplayUntilNs, nowNs() + GroupReplayWindowNs, __ATOMIC_RELEASE);
                }
                else {
                    __atomic_store_n(&groupReplayUntilNs, 0, __ATOMIC_RELEASE);
                }
                SYSLOG("VCN", "reset#%u ring=%u q=%u restarted %u/%u ok (dec=%u enc=%u mask=0x%X fault=%u irq=%u)",
                       resets, ringType, queueType, restartedCount, groupStopped, decUsers, encUsers, combinedMask,
                       hasFault ? 1U : 0U, irqOk ? 1U : 0U);
            }
            else {
                __atomic_store_n(&groupReplayUntilNs, 0, __ATOMIC_RELEASE);
                const auto failCount = __atomic_add_fetch(&vcnResetFailed, 1U, __ATOMIC_RELAXED);
                NRed::singleton().setProp32("NRedVCNResetFailed", failCount);
                combinedMask = 0;
                result       = false;
                SYSLOG("VCN", "reset#%u ring=%u q=%u restart FAILED (%u/%u, fault=%u)", resets, ringType, queueType,
                       restartedCount, groupStopped, hasFault ? 1U : 0U);
            }
        }

        if (outMask) { *outMask = combinedMask; }
        NRed::singleton().setProp32("NRedVCNResets", resets);
        return result;
    }

    template<size_t FrameSize, size_t IBOff, size_t IBSize, size_t FenceOff, size_t NopSrcOff, UInt32 FenceCmd>
    UInt32 commitVCN2FenceOnly(void* self, void* info, CommitIndirectBufferFn original,
                               [[maybe_unused]] const char* tag)
    {
        static_assert(IBOff + IBSize <= FenceOff);
        static_assert(NopSrcOff + IBSize <= FrameSize);

        if (!self || !info) { return original(self, info); }
        const auto flags  = queueField<UInt32>(info, SubmitFlagsOffset);
        const auto ibSize = queueField<UInt32>(info, SubmitIBSizeOffset);
        const bool skipIB = (flags & SubmitFlagSkipIB) != 0 || ibSize == 0;
        const auto until  = __atomic_load_n(&groupReplayUntilNs, __ATOMIC_ACQUIRE);
        const bool groupReplay = !skipIB && (flags & SubmitFlagReplay) != 0
            && __atomic_load_n(&replayFlagVerified, __ATOMIC_ACQUIRE) && until != 0 && nowNs() <= until;
        if (!skipIB && !groupReplay) { return original(self, info); }

        const auto  ts   = queueField<UInt32>(info, SubmitTimestampOffset);
        const auto* tmpl = queueField<const UInt8*>(self, ChannelTemplateOffset);
        auto*       ipi  = queueField<void*>(self, ChannelIpiOffset);
        if (!tmpl || !ipi) {
            const auto fails = __atomic_add_fetch(&vcnFenceReplayFail, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNFenceReplayFail", fails);
            return original(self, info);
        }

        const auto getCmdInfo  = reinterpret_cast<IpiGetCmdInfoFn>(queueSlot(ipi, IpiGetCmdInfoSlot));
        const auto buildCmd    = reinterpret_cast<IpiBuildCmdFn>(queueSlot(ipi, IpiBuildCmdSlot));
        const auto submitFrame = reinterpret_cast<IpiSubmitFrameFn>(queueSlot(ipi, IpiSubmitFrameSlot));
        if (!getCmdInfo || !buildCmd || !submitFrame) {
            const auto fails = __atomic_add_fetch(&vcnFenceReplayFail, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNFenceReplayFail", fails);
            return original(self, info);
        }

        const auto qType = queueField<UInt32>(self, ChannelQueueTypeOffset);
        const auto inst  = queueField<UInt32>(self, ChannelInstOffset);

        UInt8 frame[FrameSize];
        memcpy(frame, tmpl, FrameSize);
        // 用模板尾部预填充的原生 NOP 覆盖 IB 占位包，避免执行已跳过/空大小的 IB。
        memcpy(frame + IBOff, frame + NopSrcOff, IBSize);

        UInt32 cmdInfo[3]{};
        getCmdInfo(ipi, qType, inst, FenceCmd, cmdInfo);

        UInt32 buildArg[8]{};
        buildArg[0] = cmdInfo[0];
        buildArg[2] = 0x4U;
        buildArg[4] = ts;
        buildCmd(ipi, qType, inst, buildArg, frame + FenceOff);
        submitFrame(ipi, qType, inst, frame);

        const auto count = __atomic_add_fetch(&vcnFenceReplayCount, 1U, __ATOMIC_RELAXED);
        NRed::singleton().setProp32("NRedVCNFenceReplayCount", count);
        if (qType == 0) {
            const auto decCount = __atomic_add_fetch(&vcnFenceReplayDec, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNFenceReplayDec", decCount);
        }
        else {
            const auto encCount = __atomic_add_fetch(&vcnFenceReplayEnc, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNFenceReplayEnc", encCount);
        }
        if (groupReplay) {
            const auto grpSkip = __atomic_add_fetch(&vcnGroupReplaySkipped, 1U, __ATOMIC_RELAXED);
            NRed::singleton().setProp32("NRedVCNGroupReplaySkipped", grpSkip);
        }
        if (count <= 16U) {
            SYSLOG("VCN", "fence-only replay#%u %s q=%u flags=0x%X ib=%u ts=0x%X grp=%u", count, tag, qType, flags,
                   ibSize, ts, groupReplay ? 1U : 0U);
        }
        return ts;
    }

    UInt32 commitVCN2Dec(void* self, void* info)
    {
        return commitVCN2FenceOnly<DecFrameSize, DecIBOffset, DecIBSize, DecFenceOffset, DecNopSrcOffset, DecFenceCmd>(
            self, info, commitDecOriginal, "Dec");
    }

    UInt32 commitVCN2Enc(void* self, void* info)
    {
        return commitVCN2FenceOnly<EncFrameSize, EncIBOffset, EncIBSize, EncFenceOffset, EncNopSrcOffset, EncFenceCmd>(
            self, info, commitEncOriginal, "Enc");
    }

    void prepareResetProbe5000(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size, bool disabled)
    {
        if (disabled) {
            NRed::singleton().setProp32("NRedMMHubReadbackFix", 0);
            NRed::singleton().setProp32("NRedVCNReplayFlagVerified", 0);
            return;
        }
        constexpr UInt8  VmmGetterCode[] = {0x55, 0x48, 0x89, 0xE5, 0x48, 0x8B, 0x87, 0x88, 0x03, 0x00, 0x00, 0x5D, 0xC3};
        constexpr size_t TableHeader     = 2 * sizeof(mach_vm_address_t);
        constexpr size_t VmmTableNeed    = TableHeader + VmmGetterSlot + sizeof(mach_vm_address_t);

        mach_vm_address_t hwTable{0};
        if (size >= VmmTableNeed && slide <= ~mach_vm_address_t{0} - size
            && resolve(patcher, id, "__ZTV30AMDRadeonX5000_AMDGFX9Hardware", hwTable, slide, size)
            && hwTable >= slide && hwTable - slide <= size - VmmTableNeed && (hwTable % sizeof(mach_vm_address_t)) == 0)
        {
            mach_vm_address_t getter{0};
            memcpy(&getter, reinterpret_cast<const void*>(hwTable + TableHeader + VmmGetterSlot), sizeof(getter));
            if (getter >= slide && getter - slide <= size - sizeof(VmmGetterCode)
                && !memcmp(reinterpret_cast<const void*>(getter), VmmGetterCode, sizeof(VmmGetterCode)))
            {
                vmmGetterVerified = true;
            }
        }

        resolve(patcher, id,
                "__ZN25AMDRadeonX5000_AMDGFX9VMM14getVMFaultInfoE16eAMD_VM_HUB_TYPEPN23AMDRadeonX5000_AMDHWVMM13VM_FAULT_INFOE",
                getVMFaultInfo5000, slide, size);
        resolve(patcher, id, "__ZN25AMDRadeonX5000_AMDGFX9VMM12clearVMFaultE16eAMD_VM_HUB_TYPE",
                clearVMFault5000, slide, size);
        resolve(patcher, id, "__ZN23AMDRadeonX5000_AMDHWVMM17getContextForVMIDEj16eAMD_VM_HUB_TYPE",
                getContextForVMID5000, slide, size);

        // 1) MMIO 路径：在 AMDGFX9VMM::programAndInvalidateVM 中去掉只对 GFXHUB 回读 REQ 的跳过分支（75 0F -> 90 90）。
        constexpr char  InvSym[]          = "__ZN25AMDRadeonX5000_AMDGFX9VMM22programAndInvalidateVMEPK22AMD_VM_INVALIDATE_INFO";
        constexpr UInt8 InvReadbackCode[] = {
            0x48, 0x8B, 0x45, 0xD0, 0x83, 0x38, 0x00, 0x75, 0x0F, 0x8B, 0x75, 0xB8,
            0x49, 0x8B, 0x07, 0x4C, 0x89, 0xFF, 0xFF, 0x90, 0x18, 0x01, 0x00, 0x00
        };
        constexpr UInt8 Nop2[] = {0x90, 0x90};
        mach_vm_address_t invAddr{0};
        if (size >= InvReadbackVerifyWindow && resolve(patcher, id, InvSym, invAddr, slide, size)
            && invAddr >= slide && invAddr - slide <= size - InvReadbackVerifyWindow
            && !memcmp(reinterpret_cast<const void*>(invAddr + InvReadbackCheckOffset), InvReadbackCode, sizeof(InvReadbackCode)))
        {
            if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) == KERN_SUCCESS) {
                auto* jnePtr = reinterpret_cast<UInt8*>(invAddr + InvReadbackJneOffset);
                if (jnePtr[0] == 0x75 && jnePtr[1] == 0x0F) {
                    memcpy(jnePtr, Nop2, sizeof(Nop2));
                    __atomic_or_fetch(&mmhubReadbackFix, 1U, __ATOMIC_RELEASE);
                }
                MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
            }
        }

        // 2) SDMA0 路径：Hook AMDGFX9SDMAChannel::initializeVMInvalidateFrame 虚表槽，在启动期为 MMHUB 模板补齐 ENG6_REQ 回读包。
        constexpr char  SdmaVtSym[]   = "__ZTV33AMDRadeonX5000_AMDGFX9SDMAChannel";
        constexpr char  SdmaInitSym[] = "__ZN33AMDRadeonX5000_AMDGFX9SDMAChannel27initializeVMInvalidateFrameEv";
        constexpr UInt8 SdmaCheck1[]  = {
            0x8B, 0x8B, 0xC0, 0x00, 0x00, 0x00, 0x41, 0xF6, 0xC6, 0x01, 0x0F, 0x84, 0xA5, 0x01, 0x00, 0x00
        };
        constexpr UInt8 SdmaCheck2[]  = {
            0x81, 0xE1, 0x00, 0xFF, 0x00, 0xC0, 0x81, 0xC9, 0x00, 0x00, 0x05, 0x00, 0x89, 0x8B, 0xC0, 0x00, 0x00, 0x00
        };
        constexpr size_t SdmaTableNeed = TableHeader + SdmaInitVMInvSlot + sizeof(mach_vm_address_t);
        mach_vm_address_t sdmaVt{0}, sdmaInitAddr{0};
        if (size >= SdmaTableNeed && size >= SdmaInitVerifyWindow && slide <= ~mach_vm_address_t{0} - size
            && resolve(patcher, id, SdmaVtSym, sdmaVt, slide, size)
            && resolve(patcher, id, SdmaInitSym, sdmaInitAddr, slide, size)
            && sdmaVt >= slide && sdmaVt - slide <= size - SdmaTableNeed && (sdmaVt % sizeof(mach_vm_address_t)) == 0
            && sdmaInitAddr >= slide && sdmaInitAddr - slide <= size - SdmaInitVerifyWindow
            && !memcmp(reinterpret_cast<const void*>(sdmaInitAddr + SdmaInitCheck1Offset), SdmaCheck1, sizeof(SdmaCheck1))
            && !memcmp(reinterpret_cast<const void*>(sdmaInitAddr + SdmaInitCheck2Offset), SdmaCheck2, sizeof(SdmaCheck2)))
        {
            auto& slot = *reinterpret_cast<mach_vm_address_t*>(sdmaVt + TableHeader + SdmaInitVMInvSlot);
            if (slot == sdmaInitAddr && MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) == KERN_SUCCESS) {
                if (slot == sdmaInitAddr) {
                    initSDMAVMInvFrameOriginal = reinterpret_cast<InitSDMAVMInvFrameFn>(sdmaInitAddr);
                    slot                       = reinterpret_cast<mach_vm_address_t>(initSDMAVMInvalidateFrame);
                }
                MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
            }
        }

        // 3) 校验 AMDAccelChannel::replayBuffers 的 SubmitFlagReplay (0x20) 与 SubmitFlagSkipIB (0x02) 标志位，
        // 供多队列联合复位期间在 commitVCN2FenceOnly 中安全拦截不同 PID 伴随通道的重放 IB，打破乒乓复位死循环。
        constexpr char  ReplaySym[]      = "__ZN30AMDRadeonX5000_AMDAccelChannel13replayBuffersEP11IOAccelTask";
        constexpr UInt8 ReplayFlag20[]   = {0xFF, 0x90, 0x80, 0x01, 0x00, 0x00, 0x80, 0x8D, 0xB8, 0xFE, 0xFF, 0xFF, 0x20};
        constexpr UInt8 ReplayFlag02[]   = {0x80, 0x8D, 0xB8, 0xFE, 0xFF, 0xFF, 0x02};
        mach_vm_address_t replayBufAddr{0};
        bool replayVerified{false};
        if (size >= ReplayBuffersVerifyWindow && slide <= ~mach_vm_address_t{0} - size
            && resolve(patcher, id, ReplaySym, replayBufAddr, slide, size)
            && replayBufAddr >= slide && replayBufAddr - slide <= size - ReplayBuffersVerifyWindow
            && !memcmp(reinterpret_cast<const void*>(replayBufAddr + ReplayBuffersFlag20Offset), ReplayFlag20, sizeof(ReplayFlag20))
            && !memcmp(reinterpret_cast<const void*>(replayBufAddr + ReplayBuffersFlag02Offset), ReplayFlag02, sizeof(ReplayFlag02)))
        {
            replayVerified = true;
        }
        __atomic_store_n(&replayFlagVerified, replayVerified, __ATOMIC_RELEASE);
        NRed::singleton().setProp32("NRedVCNReplayFlagVerified", replayVerified ? 1U : 0U);

        NRed::singleton().setProp32("NRedMMHubReadbackFix", __atomic_load_n(&mmhubReadbackFix, __ATOMIC_ACQUIRE));
    }

    UInt32 installResetFix(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size, bool disabled)
    {
        if (disabled) { return 0; }
        constexpr char   ResetSym[]        = "__ZN26AMDRadeonX6000_AMDHWEngine5resetE18_eAMD_HW_RING_TYPEPj";
        constexpr char   EnableIrqSym[]    = "__ZN29AMDRadeonX6000_AMDVCNHWEngine24enableTimestampInterruptEv";
        constexpr size_t QueueTypeCodeOff  = 0x1A;
        constexpr size_t RingBaseCodeOff   = 0x30;
        constexpr size_t HardwareCodeOff   = 0x5D;
        constexpr size_t VerifyWindow      = 0x68;
        constexpr size_t IrqVerifyWindow   = 0x40;
        constexpr UInt8  QueueTypeCode[]   = {0x42, 0x8B, 0x8C, 0xF7, 0xA0, 0x01, 0x00, 0x00};
        constexpr UInt8  RingBaseCode[]    = {0x4E, 0x8B, 0x7C, 0xF7, 0x50};
        constexpr UInt8  HardwareCode[]    = {0x49, 0x8B, 0x7D, 0x18};
        constexpr UInt8  IrqPrologue[]     = {0x55, 0x48, 0x89, 0xE5};
        constexpr UInt8  IrqChan0Load[]    = {0x48, 0x8B, 0xBF, 0x30, 0x02, 0x00, 0x00};
        constexpr UInt8  IrqRegisterCall[] = {0xFF, 0x90, 0xE8, 0x02, 0x00, 0x00};
        constexpr UInt8  IrqSetStateCall[] = {0xFF, 0x90, 0x30, 0x03, 0x00, 0x00};

        if (!engineVtable || !initHardwareOriginal || size < VerifyWindow || slide > ~mach_vm_address_t{0} - size) {
            return 2;
        }
        mach_vm_address_t resetAddr{0}, enableIrqAddr{0};
        if (!resolve(patcher, id, ResetSym, resetAddr, slide, size)
            || resetAddr < slide || resetAddr - slide > size - VerifyWindow)
        {
            return 2;
        }
        const auto* code = reinterpret_cast<const UInt8*>(resetAddr);
        if (memcmp(code + QueueTypeCodeOff, QueueTypeCode, sizeof(QueueTypeCode))
            || memcmp(code + RingBaseCodeOff, RingBaseCode, sizeof(RingBaseCode))
            || memcmp(code + HardwareCodeOff, HardwareCode, sizeof(HardwareCode)))
        {
            SYSLOG("VCN", "reset fix: AMDHWEngine::reset layout mismatch");
            return 2;
        }

        if (!resolve(patcher, id, EnableIrqSym, enableIrqAddr, slide, size)
            || enableIrqAddr < slide || enableIrqAddr - slide > size - IrqVerifyWindow)
        {
            return 2;
        }
        const auto* irqCode = reinterpret_cast<const UInt8*>(enableIrqAddr);
        if (memcmp(irqCode + 0x00, IrqPrologue, sizeof(IrqPrologue))
            || memcmp(irqCode + 0x0A, IrqChan0Load, sizeof(IrqChan0Load))
            || memcmp(irqCode + 0x1B, IrqRegisterCall, sizeof(IrqRegisterCall))
            || memcmp(irqCode + 0x34, IrqSetStateCall, sizeof(IrqSetStateCall)))
        {
            SYSLOG("VCN", "reset fix: AMDVCNHWEngine::enableTimestampInterrupt layout mismatch");
            return 2;
        }

        auto& resetSlot     = *reinterpret_cast<mach_vm_address_t*>(engineVtable + ResetSlot);
        const auto irqSlot  = *reinterpret_cast<const mach_vm_address_t*>(engineVtable + EnableTimestampInterruptSlot);
        if (resetSlot != resetAddr || irqSlot != enableIrqAddr) { return 2; }
        if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS) { return 2; }
        if (resetSlot != resetAddr) {
            MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
            return 2;
        }
        resetEngineOriginal              = reinterpret_cast<ResetEngineAction>(resetAddr);
        enableTimestampInterruptOriginal = reinterpret_cast<EnableTimestampInterruptFn>(enableIrqAddr);
        resetSlot                        = reinterpret_cast<mach_vm_address_t>(resetEngine);
        MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);

        // 从原生 stopQueue 提取并校验 decUsers / encUsers 偏移，启用多队列联合复位。
        constexpr size_t StopVerifyWindow = 0x100;
        mach_vm_address_t stopAddr{0};
        VCNQueueDrain::Layout stopLayout{};
        if (size >= StopVerifyWindow && resolve(patcher, id, StopQueueSymbol, stopAddr, slide, size)
            && stopAddr >= slide && stopAddr - slide <= size - StopVerifyWindow
            && VCNQueueDrain::readStop(reinterpret_cast<const UInt8*>(stopAddr), StopVerifyWindow, stopLayout))
        {
            resetDecUsersOffset = stopLayout.users[0];
            resetEncUsersOffset = stopLayout.users[1];
            resetUsersVerified  = true;
        }
        else {
            resetDecUsersOffset = 0;
            resetEncUsersOffset = 0;
            resetUsersVerified  = false;
        }

        NRed::singleton().setProp32("NRedVCNResets", 0);
        NRed::singleton().setProp32("NRedVCNResetGroupCount", 0);
        NRed::singleton().setProp32("NRedVCNFaultCount", 0);
        return 1;
    }

    UInt32 installFenceReplayFix(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size, bool disabled)
    {
        if (disabled) { return 0; }
        constexpr char DecVtableSym[] = "__ZTV32AMDRadeonX6000_AMDVCN2DecChannel";
        constexpr char EncVtableSym[] = "__ZTV32AMDRadeonX6000_AMDVCN2EncChannel";
        constexpr char LlqVtableSym[] = "__ZTV35AMDRadeonX6000_AMDVCN2EncLLQChannel";
        constexpr char DecCommitSym[] =
            "__ZN32AMDRadeonX6000_AMDVCN2DecChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO";
        constexpr char EncCommitSym[] =
            "__ZN32AMDRadeonX6000_AMDVCN2EncChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO";
        constexpr char DecInitFrameSym[] =
            "__ZN32AMDRadeonX6000_AMDVCN2DecChannel36initializeIndirectCommandBufferFrameEv";
        constexpr char EncInitFrameSym[] =
            "__ZN32AMDRadeonX6000_AMDVCN2EncChannel36initializeIndirectCommandBufferFrameEv";

        constexpr size_t TableHeader     = 2 * sizeof(mach_vm_address_t);
        constexpr size_t TableNeed       = TableHeader + CommitIndirectBufferSlot + sizeof(mach_vm_address_t);
        constexpr size_t CommitWindow    = 0x1A0;
        constexpr size_t InitFrameWindow = 0x90;

        constexpr UInt8 LoadTsTmpl[]    = {0x8B, 0x5E, 0x18, 0x48, 0x8B, 0xB7, 0x58, 0x01, 0x00, 0x00};
        constexpr UInt8 DecCopySize[]   = {0xBA, 0x00, 0x01, 0x00, 0x00};
        constexpr UInt8 EncCopySize[]   = {0xBA, 0x80, 0x00, 0x00, 0x00};
        constexpr UInt8 SkipIBTest[]    = {0x41, 0xF6, 0x45, 0x00, 0x02};
        constexpr UInt8 ZeroIBTest[]    = {0x41, 0x83, 0x7D, 0x4C, 0x00};
        constexpr UInt8 DecIpiFence[]   = {0x49, 0x8B, 0xBE, 0x40, 0x01, 0x00, 0x00, 0x41, 0x8B, 0xB6,
                                           0x50, 0x01, 0x00, 0x00, 0x41, 0x8B, 0x96, 0x38, 0x01, 0x00,
                                           0x00, 0x48, 0x8B, 0x07, 0xB9, 0x02, 0x00, 0x00, 0x00};
        constexpr UInt8 EncIpiFence[]   = {0x49, 0x8B, 0xBE, 0x40, 0x01, 0x00, 0x00, 0x41, 0x8B, 0xB6,
                                           0x50, 0x01, 0x00, 0x00, 0x41, 0x8B, 0x96, 0x38, 0x01, 0x00,
                                           0x00, 0x48, 0x8B, 0x07, 0xB9, 0x15, 0x00, 0x00, 0x00};
        constexpr UInt8 IpiCall90[]     = {0xFF, 0x90, 0x90, 0x00, 0x00, 0x00};
        constexpr UInt8 DecFenceDst[]   = {0x4C, 0x8D, 0x85, 0xF0, 0xFE, 0xFF, 0xFF};
        constexpr UInt8 EncFenceDst[]   = {0x4C, 0x8D, 0x85, 0x3C, 0xFF, 0xFF, 0xFF};
        constexpr UInt8 IpiCall98[]     = {0xFF, 0x90, 0x98, 0x00, 0x00, 0x00};
        constexpr UInt8 IpiCallA0[]     = {0xFF, 0x90, 0xA0, 0x00, 0x00, 0x00};

        constexpr UInt8 DecFrameDwords[] = {0xC7, 0x87, 0xD8, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00};
        constexpr UInt8 DecInitIB[]      = {0x49, 0x8D, 0x76, 0x10};
        constexpr UInt8 DecInitFence[]   = {0x49, 0x8D, 0x76, 0x48};
        constexpr UInt8 DecInitTrap[]    = {0x49, 0x8D, 0x76, 0x68};
        constexpr UInt8 DecInitEnd[]     = {0x49, 0x83, 0xC6, 0x70};

        constexpr UInt8 EncFrameDwords[] = {0xC7, 0x87, 0xD8, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00};
        constexpr UInt8 EncInitFence[]   = {0x49, 0x8D, 0x76, 0x14};
        constexpr UInt8 EncInitTrap[]    = {0x49, 0x8D, 0x76, 0x24};
        constexpr UInt8 EncInitEnd[]     = {0x49, 0x83, 0xC6, 0x28};

        if (size < TableNeed || size < CommitWindow || slide > ~mach_vm_address_t{0} - size) { return 2; }

        mach_vm_address_t decTable{0}, encTable{0}, llqTable{0};
        mach_vm_address_t decCommit{0}, encCommit{0}, decInit{0}, encInit{0};
        const auto inRange = [slide, size](mach_vm_address_t addr, size_t need) {
            return addr >= slide && addr - slide <= size - need;
        };
        if (!resolve(patcher, id, DecVtableSym, decTable, slide, size)
            || !resolve(patcher, id, EncVtableSym, encTable, slide, size)
            || !resolve(patcher, id, LlqVtableSym, llqTable, slide, size)
            || !resolve(patcher, id, DecCommitSym, decCommit, slide, size)
            || !resolve(patcher, id, EncCommitSym, encCommit, slide, size)
            || !resolve(patcher, id, DecInitFrameSym, decInit, slide, size)
            || !resolve(patcher, id, EncInitFrameSym, encInit, slide, size)
            || !inRange(decTable, TableNeed) || (decTable % sizeof(mach_vm_address_t)) != 0
            || !inRange(encTable, TableNeed) || (encTable % sizeof(mach_vm_address_t)) != 0
            || !inRange(llqTable, TableNeed) || (llqTable % sizeof(mach_vm_address_t)) != 0
            || !inRange(decCommit, CommitWindow) || !inRange(encCommit, CommitWindow)
            || !inRange(decInit, InitFrameWindow) || !inRange(encInit, InitFrameWindow))
        {
            return 2;
        }

        const auto* decCode = reinterpret_cast<const UInt8*>(decCommit);
        const auto* encCode = reinterpret_cast<const UInt8*>(encCommit);
        const auto* decFrm  = reinterpret_cast<const UInt8*>(decInit);
        const auto* encFrm  = reinterpret_cast<const UInt8*>(encInit);
        if (memcmp(decCode + 0x023, LoadTsTmpl, sizeof(LoadTsTmpl))
            || memcmp(decCode + 0x034, DecCopySize, sizeof(DecCopySize))
            || memcmp(decCode + 0x03E, SkipIBTest, sizeof(SkipIBTest))
            || memcmp(decCode + 0x049, ZeroIBTest, sizeof(ZeroIBTest))
            || memcmp(decCode + 0x0F9, DecIpiFence, sizeof(DecIpiFence))
            || memcmp(decCode + 0x11D, IpiCall90, sizeof(IpiCall90))
            || memcmp(decCode + 0x161, DecFenceDst, sizeof(DecFenceDst))
            || memcmp(decCode + 0x16E, IpiCall98, sizeof(IpiCall98))
            || memcmp(decCode + 0x193, IpiCallA0, sizeof(IpiCallA0))
            || memcmp(encCode + 0x023, LoadTsTmpl, sizeof(LoadTsTmpl))
            || memcmp(encCode + 0x034, EncCopySize, sizeof(EncCopySize))
            || memcmp(encCode + 0x03E, SkipIBTest, sizeof(SkipIBTest))
            || memcmp(encCode + 0x049, ZeroIBTest, sizeof(ZeroIBTest))
            || memcmp(encCode + 0x0F9, EncIpiFence, sizeof(EncIpiFence))
            || memcmp(encCode + 0x11D, IpiCall90, sizeof(IpiCall90))
            || memcmp(encCode + 0x161, EncFenceDst, sizeof(EncFenceDst))
            || memcmp(encCode + 0x16E, IpiCall98, sizeof(IpiCall98))
            || memcmp(encCode + 0x193, IpiCallA0, sizeof(IpiCallA0))
            || memcmp(decFrm + 0x00A, DecFrameDwords, sizeof(DecFrameDwords))
            || memcmp(decFrm + 0x052, DecInitIB, sizeof(DecInitIB))
            || memcmp(decFrm + 0x062, DecInitFence, sizeof(DecInitFence))
            || memcmp(decFrm + 0x072, DecInitTrap, sizeof(DecInitTrap))
            || memcmp(decFrm + 0x082, DecInitEnd, sizeof(DecInitEnd))
            || memcmp(encFrm + 0x00A, EncFrameDwords, sizeof(EncFrameDwords))
            || memcmp(encFrm + 0x052, EncInitFence, sizeof(EncInitFence))
            || memcmp(encFrm + 0x062, EncInitTrap, sizeof(EncInitTrap))
            || memcmp(encFrm + 0x072, EncInitEnd, sizeof(EncInitEnd)))
        {
            SYSLOG("VCN", "fence replay fix: VCN2 commit/frame layout mismatch");
            return 2;
        }

        auto& decSlot = *reinterpret_cast<mach_vm_address_t*>(decTable + TableHeader + CommitIndirectBufferSlot);
        auto& encSlot = *reinterpret_cast<mach_vm_address_t*>(encTable + TableHeader + CommitIndirectBufferSlot);
        auto& llqSlot = *reinterpret_cast<mach_vm_address_t*>(llqTable + TableHeader + CommitIndirectBufferSlot);
        if (decSlot != decCommit || encSlot != encCommit || llqSlot != encCommit) { return 2; }

        if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS) { return 2; }
        if (decSlot != decCommit || encSlot != encCommit || llqSlot != encCommit) {
            MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
            return 2;
        }
        commitDecOriginal = reinterpret_cast<CommitIndirectBufferFn>(decCommit);
        commitEncOriginal = reinterpret_cast<CommitIndirectBufferFn>(encCommit);
        decSlot           = reinterpret_cast<mach_vm_address_t>(commitVCN2Dec);
        encSlot           = reinterpret_cast<mach_vm_address_t>(commitVCN2Enc);
        llqSlot           = reinterpret_cast<mach_vm_address_t>(commitVCN2Enc);
        MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);

        NRed::singleton().setProp32("NRedVCNFenceReplayCount", 0);
        NRed::singleton().setProp32("NRedVCNFenceReplayDec", 0);
        NRed::singleton().setProp32("NRedVCNFenceReplayEnc", 0);
        NRed::singleton().setProp32("NRedVCNGroupReplaySkipped", 0);
        NRed::singleton().setProp32("NRedVCNFenceReplayFail", 0);
        return 1;
    }

}    // namespace

void VCN::setVP9Ready(const bool available)
{
    if (!requested) { return; }
    const bool previous = __atomic_exchange_n(&vp9BackendReady, available, __ATOMIC_ACQ_REL);
    if (previous == available) { return; }
    auto* matching = IOService::serviceMatching("AMDRadeonX5000_AMDGraphicsAccelerator");
    auto* services = matching ? IOService::getMatchingServices(matching) : nullptr;
    OSSafeReleaseNULL(matching);
    if (!services) { return; }
    while (auto* service = OSDynamicCast(IOService, services->getNextObject())) {
        auto* pci = OSDynamicCast(IOPCIDevice, service->getProvider());
        if (pci && WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigVendorID) == 0x1002
            && WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigDeviceID) == NRed::singleton().getDeviceID())
        {
            publishVP9Probe(service, true);
        }
    }
    services->release();
}

void VCN::init()
{
    requested = checkKernelArgument("-NRedVideoFix");
    if (requested) {
        lilu.onKextLoadForce(&x6000);
        lilu.onKextLoadForce(&ioAccel);
    }
}
bool VCN::ready()
{
    return supported() && __atomic_load_n(&loadCompleted, __ATOMIC_ACQUIRE) && has5000 && has6000 && hooks;
}
bool  VCN::allocated() { return ready() && engineAllocated; }
void* VCN::allocateEngine()
{
    if (!ready()) {
        NRed::singleton().setProp32("NRedVCNAllocationSkipped", requested);
        return nullptr;
    }
    auto* engine    = engineClass->alloc();
    engineAllocated = engine != nullptr;
    bindEngine(engine);
    if (queueDrainRouted) {
        // kext 加载回调早于元类初始化，在分配引擎时校验对象大小。
        const auto enabled = engine && queueDrainLayoutFits();
        __atomic_store_n(&queueDrainEngine, enabled ? engine : nullptr, __ATOMIC_RELEASE);
    }
    const bool groupReady = engine && resetUsersVerified
        && resetEncUsersOffset + sizeof(UInt32) <= engineClass->getClassSize();
    __atomic_store_n(&resetGroupReady, groupReady, __ATOMIC_RELEASE);
    NRed::singleton().setProp32("NRedVCNResetGroupReady", groupReady ? 1U : 0U);
    if (!engineAllocated) { __atomic_store_n(&loadCompleted, false, __ATOMIC_RELEASE); }
    NRed::singleton().setProp32("NRedVCNEngineAllocated", engineAllocated);
    return engine;
}

void VCN::processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
{
    if (!supported()) { return; }
    if (id == ioAccel.loadIndex) {
        prepareQueueDrainWorkLoop(patcher, id, slide, size);
        return;
    }
    const auto old = id == kextRadeonX5000.loadIndex;
    if (!old && id != x6000.loadIndex) { return; }
    if (!verifyKernelABI(patcher, id, slide, size, old)) {
        if (old) { has5000 = false; }
        else {
            has6000 = hooks = false;
        }
        __atomic_store_n(&loadCompleted, false, __ATOMIC_RELEASE);
        NRed::singleton().setProp32("NRedVCNKernelABIRejected", 1);
        NRed::singleton().setProp32(old ? "NRedVCNX5000Prepared" : "NRedVCNX6000Prepared", 0);
        SYSLOG("VCN", "%s ABI mismatch; bridge disabled", old ? "X5000" : "X6000");
        return;
    }
    NRed::singleton().setProp32(old ? "NRedVCNX5000ABIValidated" : "NRedVCNX6000ABIValidated", 1);
    bool ok = true;
    for (size_t i = 0; i < arrsize(classes); ++i) {
        char name[112];
        snprintf(name, sizeof(name), "__ZN%uAMDRadeonX%s_%s10gMetaClassE", lengths[i], old ? "5000" : "6000",
                 classes[i]);
        auto& target  = old ? pairs[i].oldClass : pairs[i].newClass;
        ok           &= resolve(patcher, id, name, target, slide, size);
    }
    if (old) {
        ok &= resolve(patcher, id, "__ZN39AMDRadeonX5000_AMDAccelSharedUserClient5startEP9IOService", clientStart5000,
                      slide, size);
        ok &= resolve(patcher, id, "__ZN39AMDRadeonX5000_AMDAccelSharedUserClient4stopEP9IOService", clientStop5000,
                      slide, size);
        ok &= resolve(patcher, id, "__ZN29AMDRadeonX5000_AMDAccelShared11SurfaceCopyEPjyP12IOAccelEvent", copy5000,
                      slide, size);
        ok &=
            resolve(patcher, id, "__ZN30AMDRadeonX5000_AMDGFX9Hardware15notifyGfxAccessEv", notifyAccess, slide, size);
        KernelPatcher::RouteRequest routes[] = {
            {"__ZN37AMDRadeonX5000_AMDGraphicsAccelerator5startEP9IOService", acceleratorStart,
             acceleratorStartOriginal},
            {"__ZN37AMDRadeonX5000_AMDGraphicsAccelerator9newSharedEv", newShared, newSharedOriginal},
            {"__ZN37AMDRadeonX5000_AMDGraphicsAccelerator19newSharedUserClientEv", newClient, newClientOriginal},
            {"__ZN41AMDRadeonX5000_AMDGFX9GraphicsAccelerator15newVideoContextEv", newVideo, newVideoOriginal},
            {"__ZN31AMDRadeonX5000_IAMDSMLInterface18createSMLInterfaceEj", createSML, sml5000},
        };
        if (ok) {
            ok = patcher.routeMultiple(id, routes, arrsize(routes), slide, size);
            patcher.clearError();
        }
        has5000 = ok;
        if (ok) {
            KernelPatcher::RouteRequest route{"__ZN15OSMetaClassBase12safeMetaCastEPKS_PK11OSMetaClass", safeCast,
                                              safeCastOriginal};
            ok = patcher.routeMultipleLong(KernelPatcher::KernelID, &route, 1);
            patcher.clearError();
            has5000 = ok;
        }
        if (ok) {
            prepareQueueDrain5000(patcher, id, slide, size);
            prepareResetProbe5000(patcher, id, slide, size, checkKernelArgument("-NRedNoVCNResetFix"));
        }
    }
    else {
        ok &= resolve(patcher, id, "__ZN30AMDRadeonX6000_AMDVCN2HWEngine10gMetaClassE", engineClass, slide, size);
        ok &= resolve(patcher, id, "__ZN29AMDRadeonX6000_AMDAccelShared10gMetaClassE", sharedClass, slide, size);
        ok &= resolve(patcher, id, "__ZN39AMDRadeonX6000_AMDAccelSharedUserClient10gMetaClassE", clientClass, slide,
                      size);
        ok &= resolve(patcher, id, "__ZN42AMDRadeonX6000_AMDGFX10GraphicsAccelerator15newVideoContextEv", newVideo6000,
                      slide, size);
        ok &= resolve(patcher, id, "__ZN31AMDRadeonX6000_IAMDSMLInterface18createSMLInterfaceEj", sml6000, slide, size);
        if (ok) { ok = install(patcher, id, slide, size); }
        if (ok) {
            const auto minOn = installMinOnTime(patcher, id, slide, size, checkKernelArgument("-NRedNoVCNMinOn"));
            NRed::singleton().setProp32("NRedVCNMinOn", minOn);
            const auto noResetFix = checkKernelArgument("-NRedNoVCNResetFix");
            const auto resetFix   = installResetFix(patcher, id, slide, size, noResetFix);
            NRed::singleton().setProp32("NRedVCNResetFix", resetFix);
            const auto fenceReplayFix = installFenceReplayFix(patcher, id, slide, size, noResetFix);
            NRed::singleton().setProp32("NRedVCNFenceReplayFix", fenceReplayFix);
        }
        has6000 = hooks = ok;
        NRed::singleton().setProp32("NRedVCNIdleGfxOffFix", ok);
        queueDrainRouted = ok && installQueueDrain(patcher, id, slide, size);
        const auto waitBridged = ok && installWaitForTimestampBridge(patcher, id, slide, size);
        NRed::singleton().setProp32("NRedVCNWaitBridge", waitBridged ? 1U : 0U);
        if (waitBridged) { NRed::singleton().setProp32("NRedVCNWaitBridgeCalls", 0); }
    }
    NRed::singleton().setProp32(old ? "NRedVCNX5000Prepared" : "NRedVCNX6000Prepared", ok);
    SYSLOG("VCN", "%s prepared=%u ready=%u", old ? "X5000" : "X6000", ok, ready());
}
