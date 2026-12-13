#!/usr/bin/env python3
"""使用 CommandLineTools + MacKernelSDK 独立编译 Release 版 NootedRed.kext（无需 Xcode.app）。"""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD_DIR = ROOT / 'build/Release'
OBJ_DIR = BUILD_DIR / 'obj'

SOURCES = [
    'NootedRed/UserSurfaceSync.cpp',
    'NootedRed/UserPatchCoordinator.cpp',
    'NootedRed/UserProcessFilter.cpp',
    'NootedRed/KernelDisplayEvidence.cpp',
    'NootedRed/UserOpenGL.cpp',
    'NootedRed/UserVideoDecode.cpp',
    'NootedRed/VCN.cpp',
    'NootedRed/UMA.cpp',
    'NootedRed/PenguinWizardry/PatcherPlus.cpp',
    'NootedRed/PenguinWizardry/KernelVersion.cpp',
    'NootedRed/PenguinWizardry/RuntimeMC.cpp',
    'NootedRed/AmdAtomVramInfoIGP.cpp',
    'NootedRed/GPUDriversAMD/Accel/HWMemory.cpp',
    'NootedRed/GPUDriversAMD/Accel/HWDisplay.cpp',
    'NootedRed/GPUDriversAMD/Accel/HWAlignManager.cpp',
    'NootedRed/GPUDriversAMD/Accel/HWInterface.cpp',
    'NootedRed/Kexts.cpp',
    'NootedRed/DebugEnabler.cpp',
    'NootedRed/Backlight.cpp',
    'NootedRed/ECBacklight.cpp',
    'NootedRed/GPUDriversAMD/FB/BiosParser.cpp',
    'NootedRed/AGDP.cpp',
    'NootedRed/HWLibs.cpp',
    'NootedRed/AppleGFXHDA.cpp',
    'NootedRed/X6000FB.cpp',
    'NootedRed/AMDGFX9DCNDisplay.cpp',
    'NootedRed/AMDGFX9DCN1Display.cpp',
    'NootedRed/AMDGFX9DCN2Display.cpp',
    'NootedRed/DriverInjector.cpp',
    'NootedRed/MetalTopology.cpp',
    'NootedRed/MetalTopologyPayload.s',
    'NootedRed/X5000.cpp',
    'NootedRed/AmdAtomPspDirectoryDummy.cpp',
    'NootedRed/NRed.cpp',
    'NootedRed/Plugin.cpp',
    'Lilu/Lilu/Library/plugin_start.cpp',
]

INFO_C = '''#include <mach/mach_types.h>

extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
__private_extern__ kern_return_t NootedRed_kern_start(kmod_info_t *ki, void *data);
__private_extern__ kern_return_t NootedRed_kern_stop(kmod_info_t *ki, void *data);

__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL(org.ChefKiss.NootedRed, "1.0.0", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = NootedRed_kern_start;
__private_extern__ kmod_stop_func_t *_antimain = NootedRed_kern_stop;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
'''


def main():
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    common = [
        '-target', 'x86_64-apple-macos10.14',
        '-mkernel', '-fapple-kext',
        '-O3',
        '-fvisibility=hidden',
        '-fno-builtin',
        '-fno-non-call-exceptions',
        '-fno-asynchronous-unwind-tables',
        '-mmmx', '-msse', '-msse2', '-msse3', '-mfpmath=sse', '-mssse3',
        '-ftree-vectorize',
        '-nostdlib',
        '-Wall', '-Wextra', '-Wno-c23-extensions',
        '-DPRODUCT_NAME=NootedRed',
        '-DMODULE_VERSION=1.0.0',
        '-DKERNEL', '-DKERNEL_PRIVATE', '-DDRIVER_PRIVATE', '-DAPPLE', '-DNeXT',
        f'-I{ROOT}/Lilu/Lilu',
        f'-I{ROOT}/MacKernelSDK/Headers',
        f'-I{ROOT}/NootedRed',
    ]

    objs = []
    for rel in SOURCES:
        src = ROOT / rel
        obj = OBJ_DIR / (rel.replace('/', '_') + '.o')
        objs.append(str(obj))
        if rel.endswith('.s'):
            cmd = ['clang', '-c', '-target', 'x86_64-apple-macos10.14', str(src), '-o', str(obj)]
        else:
            cmd = ['clang++', '-x', 'c++', '-c', '-std=c++23', '-fvisibility-inlines-hidden',
                   '-fno-exceptions', '-fno-rtti'] + common + [str(src), '-o', str(obj)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write(f'Compile failed for {rel}:\n{r.stderr}\n')
            return 1

    info_c = BUILD_DIR / 'NootedRed_info.c'
    info_c.write_text(INFO_C)
    info_o = OBJ_DIR / 'NootedRed_info.o'
    r = subprocess.run(['clang', '-x', 'c', '-c', '-std=c23'] + common + [str(info_c), '-o', str(info_o)],
                       capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(f'Compile failed for NootedRed_info.c:\n{r.stderr}\n')
        return 1
    objs.append(str(info_o))

    kext = BUILD_DIR / 'NootedRed.kext'
    macos = kext / 'Contents/MacOS'
    macos.mkdir(parents=True, exist_ok=True)
    out_bin = macos / 'NootedRed'

    link_cmd = [
        'clang++',
        '-target', 'x86_64-apple-macos10.14',
        '-mkernel', '-fapple-kext',
        '-nostdlib', '-static',
        '-Xlinker', '-kext',
        '-Xlinker', '-dead_strip',
        '-Xlinker', '-no_deduplicate',
        f'-L{ROOT}/MacKernelSDK/Library/x86_64',
    ] + objs + ['-lkmod', '-o', str(out_bin)]
    r = subprocess.run(link_cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(f'Link failed:\n{r.stderr}\n')
        return 1

    subprocess.run(['strip', '-x', str(out_bin)], check=True)

    info_txt = (ROOT / 'NootedRed/Info.plist').read_text()
    for k, v in [
        ('$(EXECUTABLE_NAME)', 'NootedRed'),
        ('$(PRODUCT_BUNDLE_IDENTIFIER)', 'org.ChefKiss.NootedRed'),
        ('$(PRODUCT_NAME:rfc1034identifier)', 'NootedRed'),
        ('$(PRODUCT_NAME)', 'NootedRed'),
        ('$(MODULE_VERSION)', '1.0.0'),
    ]:
        info_txt = info_txt.replace(k, v)
    (kext / 'Contents/Info.plist').write_text(info_txt)
    print(f'Built {kext} ({out_bin.stat().st_size} bytes)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
