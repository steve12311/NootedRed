// Global Kext Info Definitions
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include <Headers/kern_patcher.hpp>
#include <Kexts.hpp>

static const char* pathRadeonX6000Framebuffer =
    "/System/Library/Extensions/AMDRadeonX6000Framebuffer.kext/Contents/MacOS/AMDRadeonX6000Framebuffer";
static const char* pathRadeonX5000HWLibs = "/System/Library/Extensions/AMDRadeonX5000HWServices.kext/Contents/PlugIns/"
                                           "AMDRadeonX5000HWLibs.kext/Contents/MacOS/AMDRadeonX5000HWLibs";
static const char* pathRadeonX5000 = "/System/Library/Extensions/AMDRadeonX5000.kext/Contents/MacOS/AMDRadeonX5000";
static const char* pathsIOGraphicsFamily[] = {
    "/System/Library/Extensions/IOGraphicsFamily.kext/IOGraphicsFamily",
    "/System/Library/Extensions/IOGraphicsFamily.kext/Contents/MacOS/IOGraphicsFamily",
};
static const char* pathBacklight   = "/System/Library/Extensions/AppleBacklight.kext/Contents/MacOS/AppleBacklight";
static const char* pathBacklightExpert =
    "/System/Library/Extensions/AppleBacklightExpert.kext/Contents/MacOS/AppleBacklightExpert";
static const char* pathMCCSControl = "/System/Library/Extensions/AppleMCCSControl.kext/Contents/MacOS/AppleMCCSControl";
static const char* pathAGDP        = "/System/Library/Extensions/AppleGraphicsControl.kext/Contents/PlugIns/"
                                     "AppleGraphicsDevicePolicy.kext/Contents/MacOS/AppleGraphicsDevicePolicy";
static const char* pathAppleGFXHDA = "/System/Library/Extensions/AppleGFXHDA.kext/Contents/MacOS/AppleGFXHDA";

KernelPatcher::KextInfo kextRadeonX6000Framebuffer{
    "com.apple.kext.AMDRadeonX6000Framebuffer", &pathRadeonX6000Framebuffer, 1, {true}, {},
    KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextRadeonX5000HWLibs{
    "com.apple.kext.AMDRadeonX5000HWLibs", &pathRadeonX5000HWLibs, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextRadeonX5000{
    "com.apple.kext.AMDRadeonX5000", &pathRadeonX5000, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextIOGraphicsFamily{
    "com.apple.iokit.IOGraphicsFamily", pathsIOGraphicsFamily, arrsize(pathsIOGraphicsFamily), {true}, {},
    KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextAppleBacklight{
    "com.apple.driver.AppleBacklight", &pathBacklight, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextAppleBacklightExpert{
    "com.apple.driver.AppleBacklightExpert", &pathBacklightExpert, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextAppleMCCSControl{
    "com.apple.driver.AppleMCCSControl", &pathMCCSControl, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextAGDP{
    "com.apple.driver.AppleGraphicsDevicePolicy", &pathAGDP, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

KernelPatcher::KextInfo kextAppleGFXHDA{
    "com.apple.driver.AppleGFXHDA", &pathAppleGFXHDA, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};

static const char* pathRadeonX6000 = "/System/Library/Extensions/AMDRadeonX6000.kext/Contents/MacOS/AMDRadeonX6000";
KernelPatcher::KextInfo kextRadeonX6000{
    "com.apple.kext.AMDRadeonX6000", &pathRadeonX6000, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded,
};
