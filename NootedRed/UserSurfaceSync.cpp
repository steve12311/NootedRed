// 在进程私有代码页应用精确版本的 Metal 修复，并保留原生调用与页面保护。
#include <Headers/kern_util.hpp>
#include <IOKit/IOLib.h>
#include <NRed.hpp>
#include <MetalTopology.hpp>
#include <MetalUMA.hpp>
#include <IOKit/IOLocks.h>
#include <PenguinWizardry/KernelVersion.hpp>
#include <UMA.hpp>
#include <UserPatchCoordinator.hpp>
#include <UserPatchMemory.hpp>
#include <UserPhaseTiming.hpp>
#include <UserRejectedCaches.hpp>
#include <UserSurfaceSync.hpp>
#include <UserSurfaceSyncData.hpp>
#include <UserSurfaceSyncResolver.hpp>
#include <VPF/DisplayManifestData.hpp>
#include <VPF/DisplayPlanAdapters.hpp>
#include <VPF/DisplayRuntime.hpp>
#include <VPF/MetalTransactionExecutor.hpp>
#include <VPF/ResolutionDiagnostics.hpp>
#include <VPF/TransactionExecutor.hpp>
#include <kern/task.h>
#include <mach/i386/vm_param.h>
#include <mach/vm_map.h>
#include <mach/vm_region.h>
#include <sys/proc.h>

namespace {

struct SharedRegionCheckArgs
{
    user_addr_t startAddress;
};
static_assert(sizeof(SharedRegionCheckArgs) == 8);
using SharedRegionCheck = int (*)(proc_t, SharedRegionCheckArgs*, int*);
using GetTaskMap = vm_map_t (*)(task_t);
using RegionRecurse     = UserPatchMemory::RegionQuery;
using CopyIn = int (*)(user_addr_t, void*, size_t);
using CopyOut = int (*)(const void*, user_addr_t, size_t);

struct MappingProbeState
{
    vm_map_t      map;
    RegionRecurse query;
};

// VPF 层不包含 Mach 头；只查询映射属性，避免完整查询逐页统计整个共享缓存区域。
bool probeMapping(void* context, UInt64 address, UInt32 depth, VPF::MappingInfo& info)
{
    const auto&                           state  = *static_cast<MappingProbeState*>(context);
    mach_vm_address_t                     region = address;
    mach_vm_size_t                        regionSize{0};
    natural_t                             regionDepth = depth;
    vm_region_submap_short_info_data_64_t raw{};
    mach_msg_type_number_t                count = VM_REGION_SUBMAP_SHORT_INFO_COUNT_64;
    if (!state.query
        || state.query(state.map, &region, &regionSize, &regionDepth, reinterpret_cast<vm_region_recurse_info_t>(&raw),
                       &count)
               != KERN_SUCCESS
        || count < VM_REGION_SUBMAP_SHORT_INFO_COUNT_64)
    {
        return false;
    }
    info = {region,         regionSize,       regionDepth,        raw.object_id,
            raw.share_mode, raw.shadow_depth, raw.is_submap != 0, (raw.protection & VM_PROT_WRITE) != 0};
    return true;
}

mach_vm_address_t originalCheck{0};
GetTaskMap getTaskMap{nullptr};
RegionRecurse queryRegion{nullptr};
CopyIn readUser{nullptr};
CopyOut writeUser{nullptr};
UInt32 seenStages{0}, appliedCount{0}, errorCount{0}, windowServerCount{0};
struct Published {
    UInt64 uuid[4], matched, reads, planState, planSites, planVerified;
    UInt64 fvrcDisplay, fvrcDisplayCold, fvrcReject, fvrcHotTotal;
    UInt64 groupsEnabled, groupsRejected, renderState, topologyState, topologyReject;
} published{};
bool renderRequested{false};
constexpr auto TopologyGroup = VPF::DisplayGroup::MetalTopology;
constexpr auto TopologyGroupBit = VPF::displayGroupBit(TopologyGroup);
constexpr auto TopologyFeature = VPF::FeatureId::DisplayMetalTopology;
const VPF::DisplayManifest* topologyManifest{nullptr};
const VPF::FeatureManifest* topologyFeatureManifest{nullptr};
IOLock* topologyLock{nullptr};
IOLock* umaLock{nullptr};
UInt32 umaPublished{0};

constexpr auto PatchCount = arrsize(UserSurfaceSyncData::SrdSharedPatches);
static_assert(PatchCount <= 16);
static_assert(UserSurfaceSyncData::MaxPatchSize <= 512);
static_assert(UserSequoiaSurfaceData::MaxPatchSize <= UserSurfaceSyncResolver::Plan::BufferSize);
constexpr UInt32 MaxPageCount = 8;
static_assert(PatchCount * 2 <= MaxPageCount);

enum class Stage : UInt32 {
    Called, OriginalError, Argument, CacheRead, CacheMismatch, CodeRead, CodeMismatch, Already,
    Mixed, NoMap, Region, Protection, Write, Restore, Rollback, Applied
};

void stage(const Stage value)
{
    static const char* const keys[] = {
        "NRedSrdSharedD00", "NRedSrdSharedD01", "NRedSrdSharedD02", "NRedSrdSharedD03",
        "NRedSrdSharedD04", "NRedSrdSharedD05", "NRedSrdSharedD06", "NRedSrdSharedD07",
        "NRedSrdSharedD08", "NRedSrdSharedD09", "NRedSrdSharedD10", "NRedSrdSharedD11",
        "NRedSrdSharedD12", "NRedSrdSharedD13", "NRedSrdSharedD14", "NRedSrdSharedD15"
    };
    const auto index = static_cast<UInt32>(value);
    // 已记录阶段只读检查，避免每次系统调用都对共享缓存行做原子写。
    if ((__atomic_load_n(&seenStages, __ATOMIC_RELAXED) & (1U << index)) != 0) { return; }
    if ((__atomic_fetch_or(&seenStages, 1U << index, __ATOMIC_RELAXED) & (1U << index)) == 0) {
        NRed::singleton().setProp32(keys[index], 1);
        SYSLOG("UserSurfaceSync", "SrdShared stage=%u", index);
    }
}

void error(const kern_return_t value)
{
    auto count = __atomic_load_n(&errorCount, __ATOMIC_RELAXED);
    while (count < 8) {
        if (__atomic_compare_exchange_n(&errorCount, &count, count + 1, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            NRed::singleton().setProp32("NRedSrdSharedLastError", static_cast<UInt32>(value));
            SYSLOG("UserSurfaceSync", "SrdShared rejected: error=0x%X", value);
            break;
        }
    }
}


// Fase 2 diagnostica: conteggio sempre attivo (pubblicato ai primi 16 e poi ogni 256);
// con -NRedRejectTrace registra pid, nome, base e UUID della cache dei primi 32 rifiuti.
bool rejectTrace{false};
struct RejectSite
{
    UInt32 count{0};
};

void reportRejection(RejectSite& site, const char* countKey, const char* pidKey, const char* const* uuidKeys,
                     const char* what, proc_t process,
                     const UInt64 base, const UInt8* uuid)
{
    const auto count = __atomic_add_fetch(&site.count, 1U, __ATOMIC_RELAXED);
    if (count <= 16 || (count & 0xFF) == 0) { NRed::singleton().setProp32(countKey, count); }
    // UUID dell'ultimo rifiuto: con la tabella dei rifiuti questo percorso è raro.
    for (UInt32 i = 0; i < 4; ++i) {
        UInt32 value;
        memcpy(&value, uuid + i * 4, sizeof(value));
        NRed::singleton().setProp32(uuidKeys[i], value);
    }
    if (!rejectTrace || count > 32) { return; }
    const auto pid = process != nullptr ? proc_pid(process) : -1;
    char       name[32]{};
    if (pid > 0) { proc_name(pid, name, sizeof(name)); }
    name[sizeof(name) - 1] = '\0';
    if (pid > 0) { NRed::singleton().setProp32(pidKey, static_cast<UInt32>(pid)); }
    SYSLOG("UserSurfaceSync", "%s rejected #%u pid=%d name=%s base=0x%llX uuid=%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-"
                   "%02X%02X%02X%02X%02X%02X",
           what, count, pid, name, base, uuid[0], uuid[1], uuid[2], uuid[3], uuid[4], uuid[5], uuid[6], uuid[7],
           uuid[8], uuid[9], uuid[10], uuid[11], uuid[12], uuid[13], uuid[14], uuid[15]);
}
RejectSite displayRejects;
UserRejectedCaches::Table rejectedCaches;
UInt32                    rejectedSkips{0};
const char* const         displayRejectUUIDKeys[] = {"NRedSrdSharedRejectUUID0", "NRedSrdSharedRejectUUID1",
                                                     "NRedSrdSharedRejectUUID2", "NRedSrdSharedRejectUUID3"};

using UserPatchMemory::Page;

// 值不变时跳过 IORegistry 写入；并发写入后复查，保证最终发布的是槽位中的最新值。
void publish(UInt64& last, const char* key, const UInt32 value)
{
    // 高位标记已发布，使首次的 0 值也会写入。
    UInt64 tagged = (1ULL << 32) | value;
    if (__atomic_exchange_n(&last, tagged, __ATOMIC_RELAXED) == tagged) { return; }
    for (;;) {
        NRed::singleton().setProp32(key, static_cast<UInt32>(tagged));
        const auto latest = __atomic_load_n(&last, __ATOMIC_RELAXED);
        if (latest == tagged) { return; }
        tagged = latest;
    }
}

// 统一执行器只接收已核验补丁与已收集页面；VM 权限与回滚仍由 UserPatchMemory 完成。
using ExecutorOps = UserPatchMemory::ExecutorOps<CopyIn, CopyOut>;

// Per-call storage: never shared between concurrent processes or held across the native syscall.
struct PatchWorkspace
{
    UserSurfaceSyncResolver::Plan plan;
    static constexpr UInt32 BufferSize = UserSurfaceSyncResolver::Plan::BufferSize;
    UInt8                         saved[PatchCount][BufferSize];
    VPF::VerifiedPatchPlan        requestPlan, topologyPlan;
    MetalTopology::Plan           topology;
    MetalUMA::Plan                uma;
    Page                          pages[MaxPageCount];
    VPF::FastResolution           fast;
    VPF::DisplayRuntime<>         runtime;
};

struct WorkspaceBuffer
{
    PatchWorkspace* value{nullptr};
    WorkspaceBuffer()
    {
        value = IONew(PatchWorkspace, 1);
        if (value) { memset(value, 0, sizeof(*value)); }
    }
    ~WorkspaceBuffer() { if (value) { IODelete(value, PatchWorkspace, 1); } }
    WorkspaceBuffer(const WorkspaceBuffer&) = delete;
    WorkspaceBuffer& operator=(const WorkspaceBuffer&) = delete;
};

__attribute__((noinline))
bool installTopology(vm_map_t map, const UInt64 base, const UInt32 major, const UInt32 deviceID,
                     UserSharedCache::Input& input, MappingProbeState& probeState, PatchWorkspace& workspace)
{
    auto& fast = workspace.fast;
    fast.begin(major, VPF::resolutionProfile(deviceID, 0), 0, probeMapping, &probeState);
    auto& runtime = workspace.runtime;
    runtime.reset(reinterpret_cast<UInt64>(map), major, deviceID, TopologyGroupBit);
    const bool resolved =
        MetalTopology::resolve(input, base, fast, *topologyFeatureManifest, workspace.topology, workspace.topologyPlan);

    ExecutorOps ops{map, queryRegion, error, readUser, writeUser};
    Page pages[2]{};
    VPF::MetalTransaction<ExecutorOps, Page, PatchWorkspace::BufferSize, 2, 1>
        transaction(ops, workspace.topologyPlan, base, workspace.saved, pages);
    VPF::MetalPrepareResult prepared;
    VPF::DisplayPlanView view;
    bool installed = false;
    bool ready = false;
    IOLockLock(topologyLock);
    const bool verified = resolved && transaction.prepare(prepared)
                          && VPF::adaptDisplayShared(view, *topologyManifest, workspace.topologyPlan)
                          && (view.installable() || view.alreadyInstalled());
    const auto feature = VPF::featureBit(TopologyFeature);
    if (runtime.verify(verified ? feature : 0, VPF::ExternalMetalBridge) && runtime.begin()) {
        ready = view.alreadyInstalled();
        if (!ready) {
            const auto committed = transaction.commit([&] { return runtime.ready(); });
            installed = committed.status == VPF::TransactionStatus::Installed;
            ready = installed;
            if (!installed) {
                runtime.failed(committed.status == VPF::TransactionStatus::CheckFailed
                               || committed.status == VPF::TransactionStatus::BeforeWriteFailed
                               || (committed.status == VPF::TransactionStatus::ProtectionFailed ? committed.restoreOk :
                                                                                                  committed.rollbackOk));
            }
        }
        if (ready) { ready = runtime.installed(feature); }
    }
    IOLockUnlock(topologyLock);

    const auto reason = runtime.result().reasons[static_cast<UInt32>(TopologyGroup)];
    publish(published.topologyState, "NRedDisplayMetalTopologyGroupState",
            static_cast<UInt32>(runtime.state(TopologyGroup)));
    publish(published.topologyReject, "NRedDisplayMetalTopologyRejectReason", static_cast<UInt32>(reason));
    if (installed && ready) { MetalTopology::report(); }
    return ready;
}

__attribute__((noinline))
void installUMA(vm_map_t map, UInt64 base, UInt32 major, UserSharedCache::Input& input, MetalUMA::Plan& plan,
                UserPatchCoordinator::Transaction* coordinator)
{
    if (!UMA::kernelReady()) { return; }

    constexpr auto Sites = MetalUMA::SiteCount;
    UInt8 saved[Sites][MetalUMA::CodeSize];
    Page pages[2 * Sites]{};
    ExecutorOps ops{map, queryRegion, error, readUser, writeUser};
    VPF::MetalTransaction<ExecutorOps, Page, MetalUMA::CodeSize, 2 * Sites, Sites>
        transaction(ops, plan.verified, base, saved, pages);
    VPF::MetalPrepareResult prepared;
    bool installed = false;
    IOLockLock(umaLock);
    if (MetalUMA::resolve(input, base, major, plan) && transaction.prepare(prepared)) {
        if (prepared.state == VPF::MetalPrepareState::AllPatched) { installed = true; }
        else if (prepared.state == VPF::MetalPrepareState::AllOriginal) {
            installed = transaction.commit([] { return UMA::kernelReady(); }).status == VPF::TransactionStatus::Installed;
        }
    }
    IOLockUnlock(umaLock);

    if (installed) {
        if (coordinator) { UserPatchCoordinator::settlePatched(coordinator->uma, plan.verified); }
        if (__atomic_exchange_n(&umaPublished, 1U, __ATOMIC_RELAXED) == 0) {
            NRed::singleton().setProp32("NRedUMAMetalApplied", 1);
        }
    }
}

// Keep this frame out of wrappedSharedRegionCheck, including in optimized Release builds.
__attribute__((noinline))
int patchSharedRegion(proc_t process, SharedRegionCheckArgs* args, const int result,
                      UserPatchCoordinator::Transaction* coordinated = nullptr)
{
    if (umaLock && coordinated) { coordinated->uma = {}; }
    if (args == nullptr || args->startAddress == 0) { stage(Stage::Argument); return result; }
    using namespace UserSurfaceSyncData;
    const UserSurfaceSyncData::Patch* patches{nullptr};
    constexpr UInt32                  patchCount = PatchCount;
    WorkspaceBuffer workspace;
    if (!workspace.value) {
        error(KERN_RESOURCE_SHORTAGE);
        return result;
    }
    UInt64      base{0};
    UInt8       header[104];
    static_assert(sizeof(header) == UserPatchCoordinator::HeaderSize);
    const bool shared = coordinated && coordinated->sharedHeader(base, header);
    if ((!shared && (readUser(args->startAddress, &base, sizeof(base)) != 0 || base == 0))
        || base >= UserSurfaceSyncResolver::UserLimit - sizeof(header) || (base & (PAGE_SIZE - 1)) != 0
        || (!shared && readUser(base, header, sizeof(header)) != 0))
    {
        stage(Stage::CacheRead);
        return result;
    }
    if (memcmp(header, CacheMagic, sizeof(CacheMagic)) != 0) {
        stage(Stage::CacheMismatch);
        return result;
    }
    auto&      plan            = workspace.value->plan;
    auto&      input           = plan.input;
    input.reader               = readUser;
    input.scanBuffer           = plan.scan;
    const auto        major    = currentKernelVersion().major();
    const auto        deviceID = NRed::singleton().getDeviceID();
    vm_map_t          map      = getTaskMap(current_task());
    if (!map) {
        stage(Stage::NoMap);
        return result;
    }
    MappingProbeState probeState{map, queryRegion};
    if (umaLock) {
        installUMA(map, base, major, input, workspace.value->uma, coordinated);
        UserSurfaceSyncResolver::restoreBudget(input, {});
    }
    bool topologyReady = false;
    if (topologyLock) {
        topologyReady = installTopology(map, base, major, deviceID, input, probeState, *workspace.value);
        UserSurfaceSyncResolver::restoreBudget(input, {});
    }
    if (!renderRequested) {
        if (coordinated && topologyReady) {
            UserPatchCoordinator::settlePatched(coordinated->display, workspace.value->topologyPlan);
        }
        return result;
    }
    UserSurfaceSyncResolver::selectMetalImages(input, base, major);
    const char* const             uuidKeys[] = {"NRedSrdSharedCacheUUID0", "NRedSrdSharedCacheUUID1",
                                                "NRedSrdSharedCacheUUID2", "NRedSrdSharedCacheUUID3"};
    for (UInt32 i = 0; i < 4; ++i) {
        UInt32 value;
        memcpy(&value, header + 88 + i * 4, sizeof(value));
        publish(published.uuid[i], uuidKeys[i], value);
    }
    // Fase 2: cache già rifiutata più volte in questo avvio (es. DriverKit): nessuna nuova scansione.
    if (renderRequested && rejectedCaches.shouldSkip(&header[88])) {
        const auto skipped = __atomic_add_fetch(&rejectedSkips, 1U, __ATOMIC_RELAXED);
        if (skipped <= 16 || (skipped & 0xFF) == 0) {
            NRed::singleton().setProp32("NRedSrdSharedRejectSkips", skipped);
        }
        stage(Stage::CacheMismatch);
        return result;
    }
    UserPhaseTiming::Timer resolveTimer(UserPhaseTiming::Phase::DisplayResolve);
    {
        auto&        fast         = workspace.value->fast;
        fast.begin(major, VPF::resolutionProfile(deviceID, 2), 0, probeMapping, &probeState);
        const bool resolved = UserSurfaceSyncResolver::resolveMetal(input, base, deviceID, plan, major, &fast);
        publish(published.fvrcDisplay, "NRedFVRCDisplayHot", fast.hot ? 1 : 0);
        publish(published.fvrcDisplayCold, "NRedFVRCDisplayCold", fast.hot ? 0 : 1);
        // 诊断：最近一次映射身份检查结果，以及累计热路径次数（前 16 次逐次、之后每 256 次发布一次）。
        publish(published.fvrcReject, "NRedFVRCMappingReject",
                __atomic_load_n(&VPF::lastMappingReject, __ATOMIC_RELAXED));
        if (const auto hot = VPF::ResolutionDiagnostics::counters.load(VPF::ResolutionEvent::Hot);
            hot <= 16 || (hot & 0xFF) == 0)
        {
            publish(published.fvrcHotTotal, "NRedFVRCHotTotal", hot > 0xFFFFFFFFULL ? 0xFFFFFFFFU : static_cast<UInt32>(hot));
        }
        if (resolved) { rejectedCaches.accept(&header[88]); }
        if (!resolved) {
            stage(Stage::CacheMismatch);
            NRed::singleton().setProp32("NRedSrdSharedDynamicRejected", 1);
            reportRejection(displayRejects, "NRedSrdSharedRejectCount", "NRedSrdSharedRejectPID",
                            displayRejectUUIDKeys, "Display", process, base, &header[88]);
            rejectedCaches.rejectMissingImages(&header[88], input);
            return result;
        }
        patches = plan.patches;
        publish(published.matched, "NRedSrdSharedDynamicMatched", 1);
        publish(published.reads, "NRedSrdSharedDynamicReads", plan.reads);
    }

    resolveTimer.stop();
    UserPhaseTiming::Timer prepareTimer(UserPhaseTiming::Phase::DisplayPrepare);
    auto& saved = workspace.value->saved;
    auto& pages = workspace.value->pages;
    const auto cache       = input.cache;
    auto& requestPlan = workspace.value->requestPlan;
    if (!VPF::adaptDisplayPatches(requestPlan, base, cache, patches, patchCount)) {
        stage(Stage::CodeMismatch);
        error(KERN_INVALID_ARGUMENT);
        return result;
    }
    // 所有匹配和保护检查由统一执行器在读阶段完成；任何 Mixed/Unknown 都不进入写入。
    ExecutorOps ops{map, queryRegion, error, readUser, writeUser};
    VPF::MetalTransaction<ExecutorOps, Page, PatchWorkspace::BufferSize, MaxPageCount, PatchCount>
                            transaction(ops, requestPlan, base, saved, pages);
    VPF::MetalPrepareResult prepared;
    if (!transaction.prepare(prepared)) {
        stage(prepared.fault == VPF::MetalPrepareFault::ReadFailed ? Stage::CodeRead : Stage::CodeMismatch);
        if (prepared.fault == VPF::MetalPrepareFault::Mismatch) { error(KERN_INVALID_ARGUMENT); }
        return result;
    }
    publish(published.planState, "NRedDisplayVPFPlanState", static_cast<UInt32>(prepared.state));
    publish(published.planSites, "NRedDisplayVPFPlanSites", transaction.siteCount());
    if (prepared.state != VPF::MetalPrepareState::AllOriginal && prepared.state != VPF::MetalPrepareState::AllPatched)
    {
        stage(Stage::Mixed);
        return result;
    }
    auto&      runtime = workspace.value->runtime;
    const auto groups  = VPF::displayGroupBit(VPF::DisplayGroup::MetalRenderCore);
    runtime.reset(reinterpret_cast<UInt64>(map), major, deviceID, groups);
    if (!runtime.verify(runtime.features(), VPF::ExternalMetalBridge) || !runtime.begin()) { return result; }
    struct RuntimeReport
    {
        VPF::DisplayRuntime<>& runtime;
        ~RuntimeReport()
        {
            publish(published.groupsEnabled, "NRedDisplayPlannerEnabled", runtime.result().enabled);
            publish(published.groupsRejected, "NRedDisplayPlannerRejected", runtime.result().rejected);
            publish(published.renderState, "NRedDisplayRenderGroupState",
                    static_cast<UInt32>(runtime.state(VPF::DisplayGroup::MetalRenderCore)));
        }
    } runtimeReport{runtime};
    if (!runtime.ready()) { return result; }
    if (prepared.state == VPF::MetalPrepareState::AllPatched) {
        runtime.installed(runtime.features());
        publish(published.planVerified, "NRedDisplayVPFPlanVerified", 1);
        stage(Stage::Already);
        if (coordinated && (!topologyLock || topologyReady)) {
            UserPatchCoordinator::settlePatched(coordinated->display, requestPlan,
                                                topologyReady ? &workspace.value->topologyPlan : nullptr);
        }
        return result;
    }
    publish(published.planVerified, "NRedDisplayVPFPlanVerified", 1);
    prepareTimer.stop();
    UserPhaseTiming::Timer writeTimer(UserPhaseTiming::Phase::DisplayWrite);
    const auto committed = transaction.commit([&] { return runtime.ready(); });
    writeTimer.stop();
    if (committed.status != VPF::TransactionStatus::Installed) {
        runtime.failed(committed.status == VPF::TransactionStatus::CheckFailed
                       || committed.status == VPF::TransactionStatus::BeforeWriteFailed
                       || (committed.status == VPF::TransactionStatus::ProtectionFailed ? committed.restoreOk :
                                                                                          committed.rollbackOk));
    }
    switch (committed.status) {
        case VPF::TransactionStatus::CheckFailed:
            stage(Stage::Region);
            return result;
        case VPF::TransactionStatus::BeforeWriteFailed:
            return result;
        case VPF::TransactionStatus::ProtectionFailed:
            stage(Stage::Protection);
            if (!committed.restoreOk) { stage(Stage::Rollback); }
            return result;
        case VPF::TransactionStatus::WriteFailed:
        case VPF::TransactionStatus::ReadbackFailed:
            stage(Stage::Write);
            error(KERN_FAILURE);
            if (!committed.rollbackOk) {
                stage(Stage::Rollback);
                error(KERN_FAILURE);
            }
            return result;
        case VPF::TransactionStatus::RestoreFailed:
            stage(Stage::Restore);
            if (!committed.rollbackOk) {
                stage(Stage::Rollback);
                error(KERN_FAILURE);
            }
            return result;
        case VPF::TransactionStatus::Installed:
            break;
    }
    runtime.installed(runtime.features());
    stage(Stage::Applied);
    if (coordinated && (!topologyLock || topologyReady)) {
        UserPatchCoordinator::settlePatched(coordinated->display, requestPlan,
                                            topologyReady ? &workspace.value->topologyPlan : nullptr);
    }
    NRed::singleton().setProp32("NRedSrdSharedDynamicApplied", 1);
    // 仅记录已完整写入并恢复 RX 的 WindowServer，避免用全局计数代替故障进程证据。
    if (process != nullptr) {
        const auto pid = proc_pid(process);
        char name[32]{};
        if (pid > 0) { proc_name(pid, name, sizeof(name)); }
        name[sizeof(name) - 1] = '\0';
        if (strcmp(name, "WindowServer") == 0) {
            auto observed = __atomic_load_n(&windowServerCount, __ATOMIC_RELAXED);
            while (observed < 4) {
                if (__atomic_compare_exchange_n(&windowServerCount, &observed, observed + 1, false,
                                                __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                    NRed::singleton().setProp32("NRedSrdSharedWindowServerPID", static_cast<UInt32>(pid));
                    NRed::singleton().setProp32("NRedSrdSharedWindowServerApplied", observed + 1);
                    SYSLOG("UserSurfaceSync", "SrdShared WindowServer patched: pid=%d count=%u", pid,
                           observed + 1);
                    break;
                }
            }
        }
    }
    auto count = __atomic_load_n(&appliedCount, __ATOMIC_RELAXED);
    while (count < 16) {
        if (__atomic_compare_exchange_n(&appliedCount, &count, count + 1, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            NRed::singleton().setProp32("NRedSrdSharedApplied", count + 1);
            SYSLOG("UserSurfaceSync", "SrdShared private Metal initialization patched: count=%u", count + 1);
            break;
        }
    }
    return result;
}

// Only the first eight calls are traced, even in RELEASE; no per-call IORegistry writes.
UInt32 hookTraceCount{0};
__attribute__((noinline))
int wrappedSharedRegionCheck(proc_t process, SharedRegionCheckArgs* args, int* returnValue)
{
    auto ticket = __atomic_load_n(&hookTraceCount, __ATOMIC_RELAXED);
    bool trace{false};
    while (ticket < 8) {
        if (__atomic_compare_exchange_n(&hookTraceCount, &ticket, ticket + 1, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            trace = true;
            break;
        }
    }
    const auto pid = trace && process != nullptr ? proc_pid(process) : -1;
    stage(Stage::Called);
    if (trace) { SYSLOG("UserSurfaceSync", "shared-region call=%u pid=%d original-enter", ticket, pid); }
    const auto result = reinterpret_cast<SharedRegionCheck>(originalCheck)(process, args, returnValue);
    if (trace) { SYSLOG("UserSurfaceSync", "shared-region call=%u pid=%d original-return=%d", ticket, pid, result); }
    if (result != 0) { stage(Stage::OriginalError); return result; }
    if (UserPatchCoordinator::deferModulePatches()) {
        if (trace) { SYSLOG("UserSurfaceSync", "shared-region call=%u pid=%d coordinated", ticket, pid); }
        return result;
    }
    if (!UserPatchCoordinator::processAllowed(process)) { return result; }
    if (trace) { SYSLOG("UserSurfaceSync", "shared-region call=%u pid=%d patch-enter", ticket, pid); }
    const auto patchedResult = patchSharedRegion(process, args, result);
    if (trace) { SYSLOG("UserSurfaceSync", "shared-region call=%u pid=%d patch-return=%d", ticket, pid, patchedResult); }
    return patchedResult;
}

} // namespace

void UserSurfaceSync::init(KernelPatcher& patcher)
{
    UserPatchCoordinator::clearDisplay();
    VPF::ResolutionDiagnostics::setEnabled(!checkKernelArgument("-NRedNoFVRC"));
    rejectTrace = checkKernelArgument("-NRedRejectTrace");
    UserPhaseTiming::setEnabled(checkKernelArgument("-NRedPhaseTiming"));
    NRed::singleton().setProp32("NRedRejectedCacheTable", rejectedCaches.init() ? 1 : 0);
    NRed::singleton().setProp32("NRedFVRCEnabled", VPF::ResolutionDiagnostics::enabled() ? 1 : 0);
    if (VPF::ResolutionDiagnostics::enabled()) {
        VPF::resolutionCache.init();
        NRed::singleton().setProp32("NRedFVRCCacheReady", VPF::resolutionCache.ready ? 1 : 0);
    }
    NRed::singleton().setProp32("NRedSharedRegionStackRevision", 1);
    NRed::singleton().setProp32("NRedCacheSectionRevision", 1);
    const auto groups = UserPatchCoordinator::requestedDisplayGroups() & VPF::MetalDisplayGroups;
    const auto deviceID = NRed::singleton().getDeviceID();
    const auto os = VPF::displayOsMask(currentKernelVersion().major());
    const auto features = VPF::displayFeaturesForGroups(groups, os, deviceID);
    renderRequested = (features & VPF::featureBit(VPF::FeatureId::DisplaySRD)) != 0
                      && UserPCIPatch::supports(UserSurfaceSyncData::DeviceIDs, deviceID);
    if ((features & VPF::featureBit(TopologyFeature)) != 0) {
        topologyManifest = VPF::DisplayManifestData::find(VPF::DisplayFeature::MetalTopology, os, deviceID);
        topologyFeatureManifest = VPF::ManifestData::find(TopologyFeature, os, deviceID);
        if (topologyManifest && topologyFeatureManifest && MetalTopology::prepare(deviceID)) {
            topologyLock = IOLockAlloc();
        }
    }
    if (UMA::enabled()) { umaLock = IOLockAlloc(); }
    if (!renderRequested && !topologyLock && !umaLock) { return; }
    if (renderRequested) { NRed::singleton().setProp32("NRedSrdSharedRequested", 1); }
    getTaskMap = reinterpret_cast<GetTaskMap>(patcher.solveSymbol(KernelPatcher::KernelID, "_get_task_map"));
    patcher.clearError();
    queryRegion = reinterpret_cast<RegionRecurse>(
        patcher.solveSymbol(KernelPatcher::KernelID, "_mach_vm_region_recurse"));
    patcher.clearError();
    readUser = reinterpret_cast<CopyIn>(patcher.solveSymbol(KernelPatcher::KernelID, "_copyin"));
    patcher.clearError();
    writeUser = reinterpret_cast<CopyOut>(patcher.solveSymbol(KernelPatcher::KernelID, "_copyout"));
    patcher.clearError();
    if (!getTaskMap || !queryRegion || !readUser || !writeUser) {
        if (topologyLock) { IOLockFree(topologyLock); topologyLock = nullptr; }
        if (umaLock) { IOLockFree(umaLock); umaLock = nullptr; }
        NRed::singleton().setProp32("NRedSrdSharedRejected", 1);
        return;
    }
    KernelPatcher::RouteRequest request{"_shared_region_check_np", wrappedSharedRegionCheck, originalCheck};
    if (!patcher.routeMultipleLong(KernelPatcher::KernelID, &request, 1)) {
        patcher.clearError();
        if (topologyLock) { IOLockFree(topologyLock); topologyLock = nullptr; }
        if (umaLock) { IOLockFree(umaLock); umaLock = nullptr; }
        NRed::singleton().setProp32("NRedSrdSharedRejected", 2);
        return;
    }
    if (renderRequested) {
        NRed::singleton().setProp32("NRedDisplayFixVersion", 4);
        NRed::singleton().setProp32("NRedDisplayFixEnabled", 1);
        NRed::singleton().setProp32("NRedSrdSharedEnabled", 1);
    }
    if (topologyLock) { NRed::singleton().setProp32("NRedMetalTopologyEnabled", 1); }
    // 另一个共享缓存模块也成功安装时，由最外层协调器持有唯一 map lease 后回调。
    UserPatchCoordinator::registerDisplay(
        [](void* process, void* args, const int result, UserPatchCoordinator::Transaction& transaction)
        {
            return patchSharedRegion(reinterpret_cast<proc_t>(process),
                                     reinterpret_cast<SharedRegionCheckArgs*>(args), result, &transaction);
        });
    UserPatchCoordinator::registerReader(readUser);
}
