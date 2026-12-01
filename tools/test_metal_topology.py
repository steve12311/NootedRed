"""用重排的共享缓存验证 Metal 拓扑解析和补丁重定位。"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROBE = r'''
#include <cassert>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <MetalTopology.hpp>
#include <NRed.hpp>
#include <UserSurfaceSyncResolver.hpp>
#include <VPF/DisplayManifestData.hpp>
#include <VPF/DisplayPlanAdapters.hpp>
#include <VPF/MetalTransactionExecutor.hpp>

static std::map<std::string, unsigned> properties;
#include "user-cache-dynamic.hpp"
using MetalTopologyData::Original;

constexpr auto& images = UserPatchProfiles::Tahoe::SurfaceImages;
constexpr UserCacheResolver::Function functions[] = {
    {0, 0, Original, sizeof(Original), nullptr, 0, nullptr, 0},
};
constexpr UInt32 vector0[] = {1, 32, 127, 4096};
constexpr UInt32 vector1[] = {1, 32, 128, 4096};

static bool probe(void* context, UInt64 address, UInt32 depth, VPF::MappingInfo& mapping)
{
    const auto text = imageAddresses[0] + 0x1000;
    if (address < text || address >= text + 0x6f000) { return false; }
    mapping = {text, 0x6f000, depth, *static_cast<const UInt32*>(context),
               VPF::MappingShareTrueShared, 0, false, false};
    return true;
}

struct PrepareOps
{
    int read(UInt64 address, void* bytes, UInt32 size) { return reader(address, bytes, size); }
    bool collectPages(UInt64 (&)[2], UInt32& count, UInt64, UInt32) { count = 1; return true; }
};

int main()
{
    VPF::resolutionCache.init();
    VPF::ResolutionDiagnostics::setEnabled(true);
    for (unsigned major : {23, 24, 25}) {
        hostMajor = major;
        for (const auto& device : UserSurfaceSyncData::DevicePatches) {
            NRed::singleton().device = device.deviceID;
            const auto os = VPF::displayOsMask(major);
            const auto* feature = VPF::ManifestData::find(VPF::FeatureId::DisplayMetalTopology, os, device.deviceID);
            const auto* display = VPF::DisplayManifestData::find(VPF::DisplayFeature::MetalTopology, os, device.deviceID);
            assert(feature && display && display->group == VPF::DisplayGroup::MetalTopology);
            assert(MetalTopology::prepare(device.deviceID));
            cache(images, functions);
            const auto address = functionAddresses[0];
            const auto first = imageAddresses[0] + 0x71100 + major * 16;
            const auto second = first + 0x80;
            put(first, vector0, sizeof(vector0));
            put(second, vector1, sizeof(vector1));
            rel(address, 332, first);
            rel(address, 407, second);
            rel(address, 468, second);
            UInt8 scan[UserSharedCache::Input::ScanSize];
            MetalTopology::Plan plan{};
            VPF::VerifiedPatchPlan verified;
            VPF::DisplayPlanView view;
            PrepareOps ops;
            UInt8 saved[1][MetalTopology::TailSize]{};
            UInt64 pages[2]{};
            VPF::MetalTransaction<PrepareOps, UInt64, MetalTopology::TailSize, 2, 1>
                transaction(ops, verified, base, saved, pages);
            UInt32 objectId = 0x1234;
            bool hot = false;
            const auto resolve = [&](const VPF::FeatureManifest* manifest = nullptr) {
                UserSharedCache::Input input{reader, {}};
                input.scanBuffer = scan;
                VPF::FastResolution fast{};
                fast.begin(major, VPF::resolutionProfile(device.deviceID, 0), 0, probe, &objectId);
                const bool resolved = MetalTopology::resolve(input, base, fast, manifest ? *manifest : *feature, plan, verified);
                hot = fast.hot;
                return resolved;
            };
            auto copied = *feature;
            const UserCacheResolver::ImageReference copiedImages[] = {copied.resolver.images[0]};
            const UserCacheResolver::Function copiedFunctions[] = {copied.resolver.functions[0]};
            const UserCacheResolver::Location copiedLocations[] = {copied.resolver.locations[0]};
            copied.resolver.images = copiedImages;
            copied.resolver.functions = copiedFunctions;
            copied.resolver.locations = copiedLocations;
            assert(resolve(&copied) && !hot);
            copied.evidence = VPF::EvidenceKind::ExactValidatedBuild;
            assert(!resolve(&copied));
            const UInt8 emptyUUID[16]{};
            put(base + 88, emptyUUID, sizeof(emptyUUID));
            assert(resolve() && hot);
            word32(second + 8, 999);
            assert(!resolve() && !hot);
            word32(second + 8, 128);
            assert(resolve() && hot);
            objectId = 0;
            assert(!VPF::adaptDisplayShared(view, *display, verified));
            VPF::MetalPrepareResult prepared;
            assert(transaction.prepare(prepared));
            assert(VPF::adaptDisplayShared(view, *display, verified) && view.installable());
            auto wrong = *display;
            wrong.sharedFeature = VPF::FeatureId::DisplaySRD;
            assert(!VPF::adaptDisplayShared(view, wrong, verified));
            wrong = *display;
            --wrong.maxPatchedBytes;
            assert(!VPF::adaptDisplayShared(view, wrong, verified));
            const auto site = verified.site(0);
            assert(site.address == address + 0x10f && site.functionIndex == 0 && site.instructionOffset == 0x10f);
            UInt8 original[MetalTopology::TailSize];
            assert(!reader(site.address, original, sizeof(original)));
            assert(std::memcmp(original, site.original, sizeof(original)) == 0);
            assert(UserSharedCache::word(site.replacement + 9) % 65536 == device.deviceID);
            put(site.address, site.replacement, site.size);
            assert(resolve() && !hot && std::memcmp(original, verified.site(0).original, sizeof(original)) == 0);
            assert(transaction.prepare(prepared));
            assert(VPF::adaptDisplayShared(view, *display, verified) && view.alreadyInstalled());
            auto bad = UInt8(Original[20] ^ 1);
            put(address + 20, &bad, 1);
            assert(!resolve());
            put(address + 20, Original + 20, 1);
            assert(resolve());
            word32(second + 8, 999);
            assert(!resolve());
            word32(second + 8, 128);
            assert(resolve());
            put(address + 0x10f, original, sizeof(original));
            rel(address, 468, first);
            assert(!resolve());
        }
    }
    puts("PASS Darwin 23–25 Metal topology resolver: six APUs, UUID-free cache reuse, relocated vectors, VPF/DVPF plan binding and mismatch rejection");
}
'''


def write_stubs(directory):
    stubs = {
        'IOKit/IOTypes.h': '#include <cstdint>\nusing UInt8=uint8_t;using UInt16=uint16_t;'
                           'using UInt32=uint32_t;using UInt64=uint64_t;\n',
        'Headers/kern_util.hpp': 'inline bool checkKernelArgument(const char*) { return true; }\n',
        'PenguinWizardry/KernelVersion.hpp': 'inline unsigned hostMajor = 25;\n'
                                            'struct TestVersion { unsigned major() const { return hostMajor; } };\n'
                                            'inline TestVersion currentKernelVersion() { return {}; }\n',
        'sys/proc.h': 'using proc_t=void*; inline int proc_pid(proc_t){return -1;}\n'
                      'inline void proc_name(int,char*,unsigned){}\n',
        'NRed.hpp': '#pragma once\n#include <IOKit/IOTypes.h>\n'
                    'struct NRed { UInt16 device{0}; UInt16 getDeviceID() const { return device; }\n'
                    'void setProp32(const char*,UInt32) {}\n'
                    'static NRed& singleton() { static NRed nred; return nred; } };\n',
    }
    for name, source in stubs.items():
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#pragma once\n' + source)


def main():
    with tempfile.TemporaryDirectory(prefix='nred-topology-') as tmp:
        directory = Path(tmp)
        write_stubs(directory)
        probe = directory / 'probe.cpp'
        executable = directory / 'probe'
        probe.write_text('#include <PenguinWizardry/KernelVersion.hpp>\n' + PROBE)
        nred = ROOT / 'NootedRed'
        subprocess.run(['xcrun', 'clang++', '-std=c++23', '-O2', '-fsanitize=address,undefined',
                        '-I' + str(directory), '-I' + str(nred), '-I' + str(ROOT / 'tools/fixtures'),
                        str(probe), str(nred / 'MetalTopology.cpp'), str(nred / 'MetalTopologyPayload.s'),
                        '-o', str(executable)], check=True, timeout=60)
        subprocess.run([str(executable)], check=True, timeout=60)


if __name__ == '__main__':
    main()
