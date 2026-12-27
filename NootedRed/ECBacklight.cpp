// EC 背光服务
// Licensed under the Thou Shalt Not Profit License version 1.5. See LICENSE for details.

#include <Backlight.hpp>
#include <ECBacklight.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOLocks.h>
#include <NRed.hpp>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <pexpert/pexpert.h>

OSDefineMetaClassAndStructors(NRedECBacklight, IOService)

namespace
{

    constexpr UInt32 kReady   = 1;
    constexpr UInt32 kFaulted = 2;
    constexpr UInt32 kProbeMs = 100;
    constexpr UInt8  kGuid[]  = {0x13, 0x96, 0x3E, 0x60, 0x25, 0xEF, 0x38, 0x43,
                                 0xA3, 0xD0, 0xC4, 0x61, 0x77, 0x51, 0x6D, 0xB7};

    // 锁随模块保留，只保护事件源的发布、通知和撤销。WMI 始终在锁外执行。
    IOSimpleLock*           updateLock   = nullptr;
    IOInterruptEventSource* updateSource = nullptr;

    struct GuidBlock
    {
        UInt8 guid[16];
        char  objectId[2];
        UInt8 instances;
        UInt8 flags;
    };
    static_assert(sizeof(GuidBlock) == 20);

    struct Arguments
    {
        UInt32 mode;
        UInt32 value;
        UInt32 result;
        UInt32 reserved[3];
    };
    static_assert(sizeof(Arguments) == 24);
    static_assert(__atomic_always_lock_free(sizeof(UInt32), nullptr));
}    // namespace

UInt32           NRedECBacklight::backendState = 0;
UInt32           NRedECBacklight::pending      = 0;
NRedECBacklight* NRedECBacklight::owner        = nullptr;

IOService* NRedECBacklight::probe(IOService* provider, SInt32* score)
{
    // ACPI 匹配可能早于 Lilu 的显卡枚举。此时只允许服务等待，不访问 WMI。
    if (!Backlight::enabled(true) || OSDynamicCast(IOACPIPlatformDevice, provider) == nullptr) { return nullptr; }
    int mode = 1;
    PE_parse_boot_argn("NRedECFix", &mode, sizeof(mode));
    if (mode != 1 && mode != 2) { return nullptr; }
    this->forceEc = mode == 2;
    return IOService::probe(provider, score);
}

bool NRedECBacklight::start(IOService* provider)
{
    if (!IOService::start(provider)) { return false; }
    this->device = OSDynamicCast(IOACPIPlatformDevice, provider);
    if (this->device == nullptr) { return false; }
    this->device->retain();
    this->loop = IOWorkLoop::workLoop();
    if (this->loop != nullptr) {
        this->timer = IOTimerEventSource::timerEventSource(this, onTimer);
        if (this->timer != nullptr && this->loop->addEventSource(this->timer) == kIOReturnSuccess) {
            this->timerAdded = true;
            this->setProperty("State", "waiting");
            if (this->timer->setTimeoutMS(kProbeMs) == kIOReturnSuccess) { return true; }
        }
    }
    this->releaseResources();
    return false;
}

void NRedECBacklight::releaseResources()
{
    if (this->timer != nullptr) {
        this->timer->cancelTimeout();
        if (this->timerAdded && this->loop != nullptr) { this->loop->removeEventSource(this->timer); }
        this->timerAdded = false;
    }
    if (this->ownsBackend) {
        IOSimpleLockLock(updateLock);
        auto source  = updateSource;
        updateSource = nullptr;
        __atomic_store_n(&backendState, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
        IOSimpleLockUnlock(updateLock);
        if (this->loop != nullptr && source != nullptr) { this->loop->removeEventSource(source); }
        OSSafeReleaseNULL(source);
        __atomic_store_n(&owner, nullptr, __ATOMIC_RELEASE);
        this->ownsBackend = false;
    }
    OSSafeReleaseNULL(this->timer);
    OSSafeReleaseNULL(this->loop);
    OSSafeReleaseNULL(this->device);
}

void NRedECBacklight::stop(IOService* provider)
{
    this->releaseResources();
    IOService::stop(provider);
}

void NRedECBacklight::free()
{
    this->releaseResources();
    IOService::free();
}

IOWorkLoop* NRedECBacklight::getWorkLoop() const { return this->loop; }

IOReturn NRedECBacklight::status()
{
    switch (__atomic_load_n(&backendState, __ATOMIC_ACQUIRE)) {
        case kReady: return kIOReturnSuccess;
        case kFaulted: return kIOReturnIOError;
        default: return kIOReturnUnsupported;
    }
}

void NRedECBacklight::requestUpdate()
{
    // 接管前的请求由 onTimer 消费。接管后只在新一批请求到达时唤醒工作循环。
    if (__atomic_exchange_n(&pending, 1, __ATOMIC_SEQ_CST) != 0
        || __atomic_load_n(&backendState, __ATOMIC_SEQ_CST) != kReady) { return; }
    IOSimpleLockLock(updateLock);
    if (updateSource != nullptr) { updateSource->interruptOccurred(nullptr, nullptr, 0); }
    IOSimpleLockUnlock(updateLock);
}

bool NRedECBacklight::evaluate(const UInt32 methodId, const UInt32 mode, const UInt32 value, UInt32& result)
{
    const Arguments args{mode, mode == 1 ? value : 0, 0, {0, 0, 0}};
    auto            instance = OSNumber::withNumber(0ULL, 32);
    auto            method   = OSNumber::withNumber(static_cast<UInt64>(methodId), 32);
    auto            input    = OSData::withBytes(&args, sizeof(args));
    if (instance == nullptr || method == nullptr || input == nullptr) {
        OSSafeReleaseNULL(instance);
        OSSafeReleaseNULL(method);
        OSSafeReleaseNULL(input);
        return false;
    }
    OSObject* parameters[] = {instance, method, input};
    OSObject* output       = nullptr;
    auto      success      = this->device->evaluateObject(this->methodName, &output, parameters, 3) == kIOReturnSuccess;
    if (success) {
        if (const auto number = OSDynamicCast(OSNumber, output)) {
            const auto returned = number->unsigned64BitValue();
            success             = returned <= 0xFFFFFFFF && (mode != 1 || returned == 0);
            result              = static_cast<UInt32>(returned);
        }
        else if (const auto data = OSDynamicCast(OSData, output)) {
            const auto bytes = data->getBytesNoCopy(8, sizeof(result));
            if (bytes != nullptr) { memcpy(&result, bytes, sizeof(result)); }
            else {
                success = false;
            }
        }
        else {
            success = false;
        }
    }
    OSSafeReleaseNULL(output);
    OSSafeReleaseNULL(instance);
    OSSafeReleaseNULL(method);
    OSSafeReleaseNULL(input);
    return success;
}

bool NRedECBacklight::prepare()
{
    OSObject*  object = nullptr;
    const auto status = this->device->evaluateObject("_WDG", &object);
    const auto data   = OSDynamicCast(OSData, object);
    if (status == kIOReturnSuccess && data != nullptr && data->getLength() % sizeof(GuidBlock) == 0) {
        const auto blocks = static_cast<const GuidBlock*>(data->getBytesNoCopy());
        for (unsigned i = 0; i < data->getLength() / sizeof(GuidBlock); i++) {
            if (memcmp(blocks[i].guid, kGuid, sizeof(kGuid)) == 0 && (blocks[i].flags & 2) != 0
                && blocks[i].instances != 0)
            {
                this->methodName[0] = 'W';
                this->methodName[1] = 'M';
                this->methodName[2] = blocks[i].objectId[0];
                this->methodName[3] = blocks[i].objectId[1];
                break;
            }
        }
    }
    OSSafeReleaseNULL(object);
    if (this->methodName[0] == 0) { return false; }

    NRedECBacklight* expected = nullptr;
    if (!__atomic_compare_exchange_n(&owner, &expected, this, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return false;
    }
    this->ownsBackend = true;
    if (updateLock == nullptr) { updateLock = IOSimpleLockAlloc(); }
    if (updateLock == nullptr) { return false; }
    const auto event = IOInterruptEventSource::interruptEventSource(this, onUpdate);
    if (event == nullptr) { return false; }
    if (this->loop->addEventSource(event) != kIOReturnSuccess) {
        event->release();
        return false;
    }
    UInt32 source = 0;
    UInt32 result = 0;
    if ((this->forceEc && !this->evaluate(2, 1, 2, result)) || !this->evaluate(2, 0, 0, source) || source != 2
        || !this->evaluate(1, 2, 0, this->maximum) || this->maximum == 0)
    {
        this->loop->removeEventSource(event);
        event->release();
        return false;
    }
    IOSimpleLockLock(updateLock);
    updateSource = event;
    IOSimpleLockUnlock(updateLock);
    this->setProperty("Maximum", static_cast<UInt64>(this->maximum), 32);
    this->setProperty("State", "ready");
    __atomic_store_n(&backendState, kReady, __ATOMIC_SEQ_CST);
    return true;
}

void NRedECBacklight::fail()
{
    this->timer->cancelTimeout();
    this->setProperty("State", "faulted");
    if (this->ownsBackend) {
        UInt32 expected = kReady;
        if (__atomic_compare_exchange_n(&backendState, &expected, kFaulted, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
        }
    }
    SYSLOG("ECBacklight", "WMI failed; further writes stopped");
}

void NRedECBacklight::onTimer(OSObject* ownerObject, IOTimerEventSource* sender)
{
    const auto self = OSDynamicCast(NRedECBacklight, ownerObject);
    if (self == nullptr) { return; }
    if (self->ownsBackend) {
        if (status() != kIOReturnSuccess) { return; }
        // 定时器可能先于更新事件到达。仅撤销过期目标，同值重发仍沿用原定时序。
        if (self->request != Backlight::currentRequest()) {
            self->ramp.target = self->ramp.applied;
        }
        else { self->advance(); }
        return;
    }
    const auto& red = NRed::singleton();
    const bool pendingGPU = red.gpuSelectionPending();
    if (!pendingGPU && !red.hasAPU()) {
        self->setProperty("State", "unavailable");
        return;
    }
    if (pendingGPU || (Backlight::currentRequest() >> 32) == 0) {
        if (sender->setTimeoutMS(kProbeMs) != kIOReturnSuccess) { self->fail(); }
        return;
    }
    if (!self->prepare()) {
        self->setProperty("State", "unavailable");
        if (self->ownsBackend) {
            __atomic_store_n(&owner, nullptr, __ATOMIC_RELEASE);
            self->ownsBackend = false;
        }
        return;
    }
    onUpdate(self, nullptr, 0);
}

void NRedECBacklight::onUpdate(OSObject* ownerObject, IOInterruptEventSource* sender, int)
{
    const auto self = OSDynamicCast(NRedECBacklight, ownerObject);
    if (self == nullptr || status() != kIOReturnSuccess || !__atomic_exchange_n(&pending, 0, __ATOMIC_SEQ_CST)) {
        return;
    }
    const auto request   = Backlight::currentRequest();
    const auto requested = static_cast<UInt32>(request);
    const auto range     = static_cast<UInt32>(request >> 32);
    if (range == 0 || requested > range) {
        self->fail();
        return;
    }
    self->request = request;
    const auto target = Backlight::scale(requested, range, self->maximum);
    // 首次手动调节从固件当前值开始。启动恢复、熄屏及无法读取起点时直接提交目标。
    if (sender && target && Backlight::smoothFramebuffer()) {
        if (!self->haveLevel) {
            UInt32 current = 0;
            if (self->evaluate(1, 0, 0, current) && current <= self->maximum) {
                self->ramp = {current, current};
            }
        }
        if (self->ramp.retarget(target)) { return; }
    }
    else {
        self->ramp = {target, target};
    }
    self->timer->cancelTimeout();
    self->advance();
}

void NRedECBacklight::advance()
{
    const auto level = this->ramp.next(this->timer);
    if (level != this->ramp.target && this->haveLevel && level == this->ramp.applied) { return; }
    UInt32 result = 0;
    if (!this->evaluate(1, 1, level, result)) {
        this->fail();
        return;
    }
    this->ramp.applied = level;
    this->haveLevel    = true;
    this->setProperty("AppliedLevel", static_cast<UInt64>(level), 32);
}
