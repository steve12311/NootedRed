// 复用原生 VCN2 引擎和客户端，修正已核实的跨驱动调用。
#include <Headers/kern_api.hpp>
#include <Headers/kern_iokit.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <VCN.hpp>
#include <VCNCapabilities.hpp>
#include <VCNKernelData.hpp>
#include <VCNKernelProfiles.hpp>
#include <VCNQueueLayout.hpp>
#include <VCNRecovery.hpp>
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
    bool                  vp9BackendReady{false};

    void (*freeEngineOriginal)(void*){nullptr};
    mach_vm_address_t engineVtable{0};
    void* bridgedEngine{nullptr};

    bool supported()
    {
        return requested && VCNCapabilities::rejection(NRed::singleton().getDeviceID(), currentKernelVersion()) == 0;
    }

    using WaitForTimestamp = bool (*)(void*, UInt32);
    WaitForTimestamp wait5000{nullptr};
    mach_vm_address_t wait6000Original{0};
    UInt32 waitBridgeCalls{0};
    constexpr char Wait5000[] = "__ZN30AMDRadeonX5000_AMDAccelChannel16waitForTimestampEj";
    constexpr char Wait6000[] = "__ZN30AMDRadeonX6000_AMDAccelChannel16waitForTimestampEj";

    constexpr char StopQueue[] = "__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel";
    constexpr char SuspendResume[] = "__ZN29AMDRadeonX6000_AMDVCNHWEngine21setSuspendResumeStateEb";
    constexpr char ResetAndReplay5000[] = "__ZN30AMDRadeonX5000_AMDAccelChannel22resetHardwareAndReplayEv";
    constexpr char ResetAndReplay6000[] = "__ZN30AMDRadeonX6000_AMDAccelChannel22resetHardwareAndReplayEv";
    RadeonImage x5000Image{}, x6000Image{};
    VCNQueueLayout::AccelChannels channels5000{}, channels6000{};
    VCNQueueLayout::DrainLayout drainLayout{};
    mach_vm_address_t stopQueueOriginal{0};
    UInt32 workLoopOwner{0};
    IOWorkLoop* (*hardwareWorkLoop)(const IOService*){nullptr};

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
        if (!supported() || !pci || !NRed::singleton().ownsIGPU(pci)
            || WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigVendorID) != 0x1002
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

    OSMetaClassBase* nativeCast(const OSMetaClassBase* object, const OSMetaClass* target)
    {
        using Cast = OSMetaClassBase* (*)(const OSMetaClassBase*, const OSMetaClass*);
        return reinterpret_cast<Cast>(safeCastOriginal)(object, target);
    }

    bool waitForTimestampBridge(void* channel, UInt32 timestamp)
    {
        if (channel && VCN::allocated() && nativeCast(static_cast<OSMetaClassBase*>(channel), pairs[2].oldClass)) {
            const auto calls = __atomic_add_fetch(&waitBridgeCalls, 1U, __ATOMIC_RELAXED);
            if (calls <= 64) { NRed::singleton().setProp32("NRedVCNWaitBridgeCalls", calls); }
            return wait5000(channel, timestamp);
        }
        return reinterpret_cast<WaitForTimestamp>(wait6000Original)(channel, timestamp);
    }

    bool installWaitBridge(const RadeonImage::Resolver& resolver)
    {
        if (!wait5000 || !resolver.method(Wait6000).data) { return false; }
        KernelPatcher::RouteRequest route{Wait6000, waitForTimestampBridge, wait6000Original};
        const bool installed = resolver.patcher.routeMultiple(resolver.id, &route, 1, resolver.image.start,
                                                               resolver.image.size);
        resolver.patcher.clearError();
        return installed;
    }

    struct QueueWorkLoop : IOWorkLoop
    {
        static bool tryEnter(IOWorkLoop* loop) { return (loop->*&QueueWorkLoop::tryCloseGate)(); }
        static void leave(IOWorkLoop* loop) { (loop->*&QueueWorkLoop::openGate)(); }
    };

    struct QueueGate
    {
        IOWorkLoop* loop;
        bool entered{false};

        bool enter() { return loop->inGate() || (entered = QueueWorkLoop::tryEnter(loop)); }
        void leave()
        {
            if (entered) { QueueWorkLoop::leave(loop); }
            entered = false;
        }
    };

    mach_vm_address_t queueSlot(const void* object, size_t slot)
    {
        return RadeonImage::read<mach_vm_address_t>(RadeonImage::read<const void*>(object, 0), slot);
    }

    LIBKERN_RETURNS_NOT_RETAINED OSMetaClassBase* getChannelForHardware(
        const void* hardware, const OSMetaClassBase* accelerator, const VCNQueueLayout::AccelChannels& layout, bool old)
    {
        if (!hardware || !accelerator || !layout.array) { return nullptr; }
        const auto getter = queueSlot(hardware, VCNQueueLayout::ChannelIndexSlot);
        const auto* acceleratorClass = old ? pairs[0].oldClass : pairs[0].newClass;
        if ((!x5000Image.contains(getter, sizeof(VCNQueueLayout::ChannelIndexGetter))
             && !x6000Image.contains(getter, sizeof(VCNQueueLayout::ChannelIndexGetter)))
            || memcmp(reinterpret_cast<const void*>(getter), VCNQueueLayout::ChannelIndexGetter,
                      sizeof(VCNQueueLayout::ChannelIndexGetter))
            || layout.count + sizeof(UInt32) > acceleratorClass->getClassSize()) { return nullptr; }
        const auto number = RadeonImage::read<UInt32>(hardware, VCNQueueLayout::ChannelIndexGetter[6]);
        const auto count = RadeonImage::read<UInt32>(accelerator, layout.count);
        if (number >= count || count > VCNQueueLayout::AccelChannels::Capacity) { return nullptr; }
        const auto* channel = RadeonImage::read<OSMetaClassBase*>(accelerator, layout.array + number * sizeof(void*));
        return channel ? nativeCast(channel, old ? pairs[2].oldClass : pairs[2].newClass) : nullptr;
    }

    LIBKERN_RETURNS_NOT_RETAINED OSMetaClassBase* suspendChannel(const void* hardware, const OSMetaClassBase* accelerator)
    {
        if (!accelerator) { return nullptr; }
        if (nativeCast(accelerator, pairs[0].oldClass)) {
            return getChannelForHardware(hardware, accelerator, channels5000, true);
        }
        if (nativeCast(accelerator, pairs[0].newClass)) {
            return getChannelForHardware(hardware, accelerator, channels6000, false);
        }
        return nullptr;
    }

    LIBKERN_RETURNS_NOT_RETAINED OSMetaClassBase* getDrainChannel(void* engine, IOService* accelerator, UInt32 queue)
    {
        auto* hardware = RadeonImage::read<void*>(engine, drainLayout.channels[queue]);
        return getChannelForHardware(hardware, accelerator, channels5000, true);
    }

    enum class QueueDrainResult { Skipped, Completed, TimestampChanged };

    QueueDrainResult waitForQueue(void* engine, IOService* accelerator, UInt32 first, QueueGate& gate)
    {
        const auto usersOffset = drainLayout.stop.users[first == 0 ? 0 : 1];
        if (RadeonImage::read<UInt8>(engine, drainLayout.stop.enabled) != 1
            || !RadeonImage::read<UInt32>(engine, usersOffset)) { return QueueDrainResult::Skipped; }

        const auto end = first == 0 ? 1U : 3U;
        OSMetaClassBase* channels[3]{};
        UInt32 submitted[3]{};
        for (auto i = first; i < end; ++i) {
            channels[i] = getDrainChannel(engine, accelerator, i);
            if (!channels[i]) { return QueueDrainResult::Skipped; }
            submitted[i] = RadeonImage::read<UInt32>(channels[i], drainLayout.submitted);
        }
        for (auto i = first; i < end; ++i) { static_cast<OSObject*>(channels[i])->retain(); }

        // 等待完成事件时释放本钩子取得的 gate，调用方持有的 gate 由调用方管理。
        gate.leave();
        auto result = QueueDrainResult::Skipped;
        bool completed = true;
        for (auto i = first; i < end && completed; ++i) { completed = wait5000(channels[i], submitted[i]); }
        if (completed && gate.enter() && engine == __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE)
            && RadeonImage::read<IOService*>(engine, drainLayout.accelerator) == accelerator
            && RadeonImage::read<void*>(accelerator, workLoopOwner) && hardwareWorkLoop(accelerator) == gate.loop
            && RadeonImage::read<UInt8>(engine, drainLayout.stop.enabled) == 1) {
            const auto users = RadeonImage::read<UInt32>(engine, usersOffset);
            if (users) {
                result = QueueDrainResult::Completed;
                for (auto i = first; i < end; ++i) {
                    if (getDrainChannel(engine, accelerator, i) != channels[i]) {
                        result = QueueDrainResult::Skipped;
                        break;
                    }
                    if (users == 1 && RadeonImage::read<UInt32>(channels[i], drainLayout.submitted) != submitted[i]) {
                        result = QueueDrainResult::TimestampChanged;
                    }
                }
            }
        }
        for (auto i = first; i < end; ++i) { static_cast<OSObject*>(channels[i])->release(); }
        return result;
    }

    bool drainLayoutFits()
    {
        const auto engineSize = engineClass->getClassSize();
        return drainLayout.accelerator + sizeof(void*) <= engineSize
            && drainLayout.channels[2] + sizeof(void*) <= engineSize
            && drainLayout.stop.users[1] + sizeof(UInt32) <= engineSize
            && workLoopOwner + sizeof(void*) <= pairs[0].oldClass->getClassSize()
            && drainLayout.submitted + sizeof(UInt32) <= pairs[2].oldClass->getClassSize();
    }

    bool stopQueue(void* engine, UInt32 channel)
    {
        const auto original = reinterpret_cast<bool (*)(void*, UInt32)>(stopQueueOriginal);
        if (channel < VCNQueueLayout::DecodeChannel || channel > VCNQueueLayout::EncodeChannel + 1
            || !engine || engine != __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE) || !drainLayoutFits()) {
            return original(engine, channel);
        }

        auto* accelerator = RadeonImage::read<IOService*>(engine, drainLayout.accelerator);
        if (!accelerator || !nativeCast(accelerator, pairs[0].oldClass)
            || !RadeonImage::read<void*>(accelerator, workLoopOwner)) {
            return original(engine, channel);
        }
        auto* loop = hardwareWorkLoop(accelerator);
        if (!loop) { return original(engine, channel); }
        accelerator->retain();
        loop->retain();
        QueueGate gate{loop};
        const auto first = channel == VCNQueueLayout::DecodeChannel ? 0U : 1U;
        auto result = gate.enter() ? waitForQueue(engine, accelerator, first, gate) : QueueDrainResult::Skipped;
        for (unsigned retries = 0; result == QueueDrainResult::TimestampChanged && retries < 3; ++retries) {
            result = waitForQueue(engine, accelerator, first, gate);
        }
        if (result != QueueDrainResult::Completed) { gate.leave(); }
        const bool stopped = original(engine, channel);
        gate.leave();
        loop->release();
        accelerator->release();
        return stopped;
    }

    void prepareDrainWorkLoop(const RadeonImage::Resolver& resolver)
    {
        const auto getter = resolver.method("__ZNK22IOGraphicsAccelerator219getHardwareWorkLoopEv");
        constexpr char LoadOwner[] = "\x55\x48\x89\xE5\x48\x8B\x87";
        constexpr char LoadLoop[] = "\x48\x8B\x40\x58\x5D\xC3";
        constexpr size_t OwnerOffset = sizeof(LoadOwner) - 1;
        constexpr size_t LoopOffset = OwnerOffset + sizeof(UInt32);
        if (getter.size < LoopOffset + sizeof(LoadLoop) - 1 || memcmp(getter.data, LoadOwner, OwnerOffset)
            || memcmp(getter.data + LoopOffset, LoadLoop, sizeof(LoadLoop) - 1)) { return; }
        const auto owner = RadeonImage::read<UInt32>(getter.data, OwnerOffset);
        if (owner < sizeof(void*) || owner > 0xFFF8 || owner % sizeof(void*)) { return; }
        workLoopOwner = owner;
        hardwareWorkLoop = reinterpret_cast<decltype(hardwareWorkLoop)>(getter.data);
    }

    bool installSuspendLookup(const RadeonImage::Resolver& resolver)
    {
        const auto stop = resolver.method(StopQueue);
        const auto suspend = resolver.method(SuspendResume, 0x500);
        const auto replay = resolver.method(ResetAndReplay6000);
        const auto wait = resolver.symbol(Wait6000);
        VCNQueueLayout::AccelChannels channels{};
        VCNQueueLayout::DrainLayout checked{};
        if (!channels5000.array || !stop.data || !suspend.data || !replay.data || !wait
            || !VCNQueueLayout::readAccelChannels(replay.data, replay.size, reinterpret_cast<const UInt8*>(wait),
                                                  channels)
            || !VCNQueueLayout::readStop(stop.data, stop.size, checked.stop)
            || !VCNQueueLayout::readSuspend(suspend.data, suspend.size, reinterpret_cast<const UInt8*>(wait), checked)
            || checked.submitted != channels.submitted || checked.submitted != channels5000.submitted) {
            return false;
        }

        size_t offsets[VCNQueueLayout::SuspendLookups]{};
        return resolver.install([&] {
            return VCNQueueLayout::findSuspendLookups(suspend.data, suspend.size, checked.accelerator, offsets);
        }, [&] {
            x6000Image = resolver.image;
            channels6000 = channels;
            drainLayout = checked;
            for (const auto offset : offsets) {
                VCNQueueLayout::replaceSuspendLookup(suspend.data + offset, reinterpret_cast<uintptr_t>(suspendChannel));
            }
        });
    }

    bool installQueueDrain(const RadeonImage::Resolver& resolver)
    {
        if (!hardwareWorkLoop || !drainLayout.submitted) { return false; }
        KernelPatcher::RouteRequest route{StopQueue, stopQueue, stopQueueOriginal};
        const bool installed = resolver.patcher.routeMultiple(resolver.id, &route, 1, resolver.image.start,
                                                               resolver.image.size);
        resolver.patcher.clearError();
        return installed;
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

    void bindEngine(void* engine)
    {
        if (!engine || !engineVtable || *static_cast<const mach_vm_address_t*>(engine) != engineVtable) { return; }
        void* empty{nullptr};
        if (__atomic_compare_exchange_n(&bridgedEngine, &empty, engine, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
            VCNRecovery::bind(engine, engineClass->getClassSize());
        }
    }

    void freeEngine(void* self)
    {
        if (self == __atomic_load_n(&bridgedEngine, __ATOMIC_ACQUIRE)) {
            VCNRecovery::unbind(self);
            __atomic_store_n(&bridgedEngine, nullptr, __ATOMIC_RELEASE);
        }
        freeEngineOriginal(self);
    }

    void installEngineFree(const RadeonImage::Resolver& resolver)
    {
        const auto table = resolver.table("__ZTV30AMDRadeonX6000_AMDVCN2HWEngine");
        const auto free = resolver.symbol("__ZN30AMDRadeonX6000_AMDVCN2HWEngine4freeEv");
        auto* slot = resolver.image.slot(table, free);
        if (!slot) { return; }
        resolver.install([&] {
            return resolver.image.slot(table, free) == slot;
        }, [&] {
            freeEngineOriginal = reinterpret_cast<decltype(freeEngineOriginal)>(free);
            *slot = reinterpret_cast<mach_vm_address_t>(freeEngine);
            engineVtable = table;
        });
    }

    bool locateCalls(RadeonImage::Window method, const VCNKernelData::Patch* patches, size_t count,
                     mach_vm_address_t* addresses, bool verify)
    {
        // 同一个方法可能重复调用同一 getter。核对全部调用的次数、顺序和接收者，避免选中其他对象的同号槽。
        if (!method.data || !count) { return false; }
        size_t found = 0;
        for (size_t index = 0; index < count;) {
            const auto& patch = patches[index];
            size_t end = index + 1;
            while (end < count && !memcmp(patches[end].original, patch.original, sizeof(patch.original))) { ++end; }
            size_t offset = 0;
            while (KernelPatcher::findPattern(patch.original, nullptr, sizeof(patch.original), method.data,
                                              method.size, &offset)) {
                if (found >= end || offset < 10) { return false; }
                const auto* call = method.data + offset;
                const auto address = reinterpret_cast<mach_vm_address_t>(call);
                if ((found && addresses[found - 1] >= address) || (verify && addresses[found] != address)
                    || memcmp(call - 3, "\x48\x8B\x07", 3)) { return false; }
                if (patch.original[2] == 0xB0 && patch.original[3] == 2) {
                    if (memcmp(call - 10, "\x49\x8B\xBE\xF8\x10\0\0", 7)) { return false; }
                }
                else {
                    constexpr char channel[] = "__ZN27AMDRadeonX6000_AMDHWChannel";
                    const auto receiver = !strncmp(patch.symbol, channel, sizeof(channel) - 1) ? 0x20 : 0x18;
                    if ((call[-7] != 0x48 && call[-7] != 0x49) || call[-6] != 0x8B
                        || (call[-5] != 0x7B && call[-5] != 0x7E && call[-5] != 0x7F)
                        || call[-4] != receiver) { return false; }
                }
                addresses[found++] = address;
                ++offset;
            }
            if (found != end) { return false; }
            index = end;
        }
        return true;
    }

    bool install(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
    {
        const RadeonImage::Resolver resolver{patcher, id, {slide, size}};
        size_t patchCount{0};
        const auto* patches = VCNKernelProfiles::patches(currentKernelVersion().major(), patchCount);
        if (!patches || patchCount == 0 || patchCount > 32) { return false; }
        mach_vm_address_t addresses[32]{}, functions[32]{};
        const auto signal = resolver.symbol("__ZN26AMDRadeonX6000_AMDHardware22signalGPUWorkSubmittedEv");
        if (!signal) { return false; }
        for (size_t i = 0; i < patchCount; ++i) {
            if (i && !strcmp(patches[i - 1].symbol, patches[i].symbol)) { continue; }
            functions[i] = resolver.symbol(patches[i].symbol);
            if (!functions[i]) { return false; }
            for (size_t j = 0; j < i; ++j) {
                if (functions[j] == functions[i]) { return false; }
            }
        }
        bool verify = false;
        const bool installed = resolver.install([&] {
            for (size_t i = 0; i < patchCount;) {
                size_t end = i + 1;
                while (end < patchCount && !functions[end]) { ++end; }
                const auto method = resolver.image.method(functions[i], 0x1000);
                if (!locateCalls(method, patches + i, end - i, addresses + i, verify)) { return false; }
                i = end;
            }
            for (size_t i = 0; i < patchCount; ++i) {
                if (patches[i].newSlot) { continue; }
                const auto next = addresses[i] + 5;
                if (signal >= next ? signal - next > 0x7FFFFFFFULL : next - signal > 0x80000000ULL) { return false; }
            }
            verify = true;
            return true;
        }, [&] {
            for (size_t i = 0; i < patchCount; ++i) {
                const auto& patch = patches[i];
                UInt8 replacement[6];
                memcpy(replacement, patch.original, sizeof(replacement));
                if (patch.newSlot) { memcpy(replacement + 2, &patch.newSlot, sizeof(patch.newSlot)); }
                else {
                    const auto displacement = static_cast<SInt32>(signal - addresses[i] - 5);
                    replacement[0] = 0xE8;
                    memcpy(replacement + 1, &displacement, sizeof(displacement));
                    replacement[5] = 0x90;
                }
                memcpy(reinterpret_cast<void*>(addresses[i]), replacement, sizeof(replacement));
            }
        });
        if (!installed) {
            SYSLOG("VCN", "kernel call patch rejected");
            return false;
        }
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
        if (pci && NRed::singleton().ownsIGPU(pci)
            && WIOKit::readPCIConfigValue(pci, WIOKit::kIOPCIConfigVendorID) == 0x1002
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
    if (!engineAllocated) { __atomic_store_n(&loadCompleted, false, __ATOMIC_RELEASE); }
    NRed::singleton().setProp32("NRedVCNEngineAllocated", engineAllocated);
    return engine;
}

void VCN::processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
{
    if (!supported()) { return; }
    if (id == kextRadeonX5000HWLibs.loadIndex) {
        VCNRecovery::setHWLibs({slide, size});
        return;
    }
    if (id == ioAccel.loadIndex) {
        prepareDrainWorkLoop({patcher, id, {slide, size}});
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
            const RadeonImage::Resolver resolver{patcher, id, {slide, size}};
            wait5000 = reinterpret_cast<WaitForTimestamp>(resolver.method(Wait5000).data);
            const auto replay = resolver.method(ResetAndReplay5000);
            if (wait5000 && replay.data && VCNQueueLayout::readAccelChannels(
                    replay.data, replay.size, reinterpret_cast<const UInt8*>(wait5000), channels5000)) {
                x5000Image = resolver.image;
            }
            VCNRecovery::prepareFaultAccess(resolver);
            VCNRecovery::prepareReplayFlags(resolver);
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
        const RadeonImage::Resolver resolver{patcher, id, {slide, size}};
        const bool waitBridge = ok && installWaitBridge(resolver);
        NRed::singleton().setProp32("NRedVCNWaitBridge", waitBridge);
        const bool suspendLookup = waitBridge && installSuspendLookup(resolver);
        NRed::singleton().setProp32("NRedVCNSuspendLookup", suspendLookup);
        ok = suspendLookup && install(patcher, id, slide, size);
        if (ok) {
            installEngineFree(resolver);
            VCNRecovery::install(resolver, engineVtable);
            NRed::singleton().setProp32("NRedVCNQueueDrain", installQueueDrain(resolver));
        }
        has6000 = hooks = ok;
        NRed::singleton().setProp32("NRedVCNIdleGfxOffFix", ok);
    }
    NRed::singleton().setProp32(old ? "NRedVCNX5000Prepared" : "NRedVCNX6000Prepared", ok);
    SYSLOG("VCN", "%s prepared=%u ready=%u", old ? "X5000" : "X6000", ok, ready());
}
