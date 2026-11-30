#include <Headers/kern_util.hpp>
#include <MetalTopology.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <UserSurfaceSyncResolver.hpp>

extern "C" const UInt8 metalTopology[], metalTopologyPCI[], metalTopologyEnd[];
extern "C" const UInt8 metalTopologyRef0[], metalTopologyRef1[];

namespace
{
#include "MetalTopologyOriginal.inc"

    constexpr UInt32 PatchOffset = 0x10f;
    static_assert(sizeof(Original) == PatchOffset + MetalTopology::TailSize);
    constexpr UserCacheResolver::ImageReference Images[] = {
        {UserSurfaceSyncData::DriverPath, sizeof(UserSurfaceSyncData::DriverPath)},
    };
    constexpr UserCacheResolver::Location Locations[] = {{0, PatchOffset}};
    constexpr UserCacheResolver::Reference OriginalRefs[] = {{332, 0, 0, 0}, {407, 0, 0, 0}, {468, 0, 0, 0}};
    constexpr UInt32 Constant0[] = {1, 32, 127, 4096};
    constexpr UInt32 Constant1[] = {1, 32, 128, 4096};

    UserCacheResolver::Reference patchedRefs[2]{};
    UInt8 replacement[MetalTopology::TailSize]{};
    UInt32 reported{0};

    bool verifyVector(UserSharedCache::Input& input, const UserSharedCache::Image& image, const UInt64 address,
                      const UInt32 offset, const UInt32 (&expected)[4], UInt64& target)
    {
        UInt8 field[4];
        UInt32 vector[4];
        return input.read(address + offset, field, sizeof(field))
               && UserSharedCache::relativeTarget(address + offset, 0, field, target)
               && (target & 15) == 0
               && image.constant(target) && image.constant(target + sizeof(vector) - sizeof(UInt32))
               && input.read(target, vector, sizeof(vector)) && memcmp(vector, expected, sizeof(vector)) == 0;
    }
}

bool MetalTopology::prepare()
{
    const auto major = currentKernelVersion().major();
    if (major < 23 || major > 25
        || !checkKernelArgument("-NRedDisplayFix")) {
        return false;
    }
    const auto start = reinterpret_cast<uintptr_t>(metalTopology);
    const auto pciOffset = reinterpret_cast<uintptr_t>(metalTopologyPCI) - start;
    const auto firstRef = reinterpret_cast<uintptr_t>(metalTopologyRef0) - start;
    const auto secondRef = reinterpret_cast<uintptr_t>(metalTopologyRef1) - start;
    const UInt16 device = NRed::singleton().getDeviceID();
    if (reinterpret_cast<uintptr_t>(metalTopologyEnd) - start != TailSize || pciOffset > TailSize - sizeof(device)
        || firstRef > TailSize - 4 || secondRef > TailSize - 4 || firstRef >= secondRef) { return false; }
    memcpy(replacement, metalTopology, TailSize);
    memcpy(replacement + pciOffset, &device, sizeof(device));
    patchedRefs[0].offset = PatchOffset + static_cast<UInt32>(firstRef);
    patchedRefs[1].offset = PatchOffset + static_cast<UInt32>(secondRef);
    return true;
}

bool MetalTopology::resolve(UserSharedCache::Input& input, const UInt64 base, VPF::FastResolution& fast, Plan& plan)
{
    UserSharedCache::Image image{};
    input.selectImages(base, Images, 1);
    if (!UserSurfaceSyncResolver::imageForCache(input, base, image)) { return false; }

    const UserCacheResolver::Function initializer{
        0, 0, Original, sizeof(Original), OriginalRefs, 3, patchedRefs, 2};
    const UserSurfaceSyncData::Patch reference{0, Original + PatchOffset, replacement, TailSize};
    const auto verifyTargets = [&](const UInt64 address, const bool patched)
    {
        const auto* refs = patched ? patchedRefs : OriginalRefs;
        UInt64 first, second, third;
        if (!verifyVector(input, image, address, refs[0].offset, Constant0, first)
            || !verifyVector(input, image, address, refs[1].offset, Constant1, second)
            || (!patched && (!verifyVector(input, image, address, refs[2].offset, Constant1, third) || second != third))) {
            return false;
        }

        memcpy(plan.original, reference.original, TailSize);
        memcpy(plan.replacement, reference.patched, TailSize);
        const auto tail = address + PatchOffset;
        return UserSharedCache::setRelative(plan.original, OriginalRefs[0].offset - PatchOffset, tail, first)
               && UserSharedCache::setRelative(plan.original, OriginalRefs[1].offset - PatchOffset, tail, second)
               && UserSharedCache::setRelative(plan.original, OriginalRefs[2].offset - PatchOffset, tail, second)
               && UserSharedCache::setRelative(plan.replacement, patchedRefs[0].offset - PatchOffset, tail, first)
               && UserSharedCache::setRelative(plan.replacement, patchedRefs[1].offset - PatchOffset, tail, second);
    };

    constexpr UInt32 functionImages[] = {0};
    constexpr auto group = VPF::FunctionGroup::DisplayTopology;
    UserCacheResolver::ImageBounds bounds{};
    UserCacheResolver::KnownLocation known[1]{};
    UInt64 address{0};
    bool patched{false};
    if (UserSurfaceSyncResolver::imageBounds(image, bounds)
        && fast.observeImages(input.cache.address, input.cache.size, &bounds, Images, 1)
        && fast.lookup(group, functionImages, 1, known)) {
        const auto budget = UserSurfaceSyncResolver::saveBudget(input);
        if (image.text.contains(known[0].address, sizeof(Original))
            && UserCacheResolver::matches(input, known[0].address, initializer, 0, known[0].patched,
                                          &reference, Locations, 1)
            && verifyTargets(known[0].address, known[0].patched)) {
            address = known[0].address;
        }
        else {
            UserSurfaceSyncResolver::restoreBudget(input, budget);
            fast.rejectHot();
        }
    }
    if (!address) {
        if (!UserCacheResolver::find(input, image.text, initializer, 0, &reference, Locations, 1, address,
                                      patched, verifyTargets)) { return false; }
        const UserCacheResolver::KnownLocation located[] = {{address, patched}};
        fast.publish(group, located, functionImages, 1);
    }
    plan.patch = {address + PatchOffset - base, plan.original, plan.replacement, TailSize};
    return true;
}

void MetalTopology::report(proc_t process)
{
    auto& nred = NRed::singleton();
    if (__atomic_exchange_n(&reported, 1U, __ATOMIC_RELAXED) == 0) {
        nred.setProp32("NRedMetalTopologyApplied", 1);
    }
    const auto pid = process ? proc_pid(process) : -1;
    char name[32]{};
    if (pid > 0) { proc_name(pid, name, sizeof(name)); }
    name[sizeof(name) - 1] = '\0';
    if (strcmp(name, "Weather") == 0) {
        nred.setProp32("NRedMetalTopologyWeatherPID", static_cast<UInt32>(pid));
    }
}
