#!/usr/bin/env python3
"""用 macOS Command Line Tools 和工程的 Release 源文件清单构建 x86_64 kext。"""
import argparse
from pathlib import Path
import plistlib
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build/standalone'


def project():
    path = ROOT / 'NootedRed.xcodeproj/project.pbxproj'
    data = plistlib.loads(subprocess.check_output(['plutil', '-convert', 'xml1', '-o', '-', path], timeout=30))
    objects = data['objects']
    root = objects[data['rootObject']]
    target, = [objects[t] for t in root['targets'] if objects[t]['name'] == 'NootedRed']

    def release(node):
        configs = objects[node['buildConfigurationList']]['buildConfigurations']
        config, = [objects[c] for c in configs if objects[c]['name'] == 'Release']
        return config['buildSettings']

    settings = {**release(root), **release(target)}
    parents = {child: key for key, obj in objects.items() if obj['isa'] == 'PBXGroup'
               for child in obj['children']}

    def resolve(key):
        obj = objects[key]
        if obj['sourceTree'] == 'SOURCE_ROOT' or key == root['mainGroup']:
            return ROOT / obj.get('path', '')
        if obj['sourceTree'] != '<group>':
            raise ValueError(f"未知源文件目录 {obj}")
        return resolve(parents[key]) / obj.get('path', '')

    phase, = [objects[key] for key in target['buildPhases'] if objects[key]['isa'] == 'PBXSourcesBuildPhase']
    files = [resolve(objects[key]['fileRef']) for key in phase['files']]
    return settings, [src for src in files if src.suffix != '.hpp']


def run(*cmd):
    subprocess.run(cmd, check=True, timeout=90)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--lilu', type=Path, default=ROOT / 'Lilu')
    parser.add_argument('--sdk', type=Path, default=ROOT / 'MacKernelSDK')
    args = parser.parse_args()
    settings, files = project()
    product = 'NootedRed'
    version = settings['MODULE_VERSION']
    identifier = settings['MODULE_NAME']
    deployment = settings['MACOSX_DEPLOYMENT_TARGET']
    target = ['-target', f'x86_64-apple-macos{deployment}']
    flags = [*target, '-mkernel', '-O3', '-fvisibility=hidden', *settings['OTHER_CFLAGS'],
             f'-DPRODUCT_NAME={product}', f'-DMODULE_VERSION={version}', '-DKERNEL', '-DKERNEL_PRIVATE',
             '-DDRIVER_PRIVATE', '-DAPPLE', '-DNeXT', f'-I{args.lilu}/Lilu', f'-I{args.sdk}/Headers',
             f'-I{ROOT/product}']
    BUILD.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        objects = []
        for src in files:
            if src.is_relative_to(ROOT/'Lilu'):
                src = args.lilu / src.relative_to(ROOT/'Lilu')
            obj = Path(tmp) / f'{len(objects)}.o'
            if src.suffix == '.s':
                run('clang', *target, '-c', src, '-o', obj)
            elif src.suffix == '.cpp':
                run('clang++', '-c', '-fapple-kext', '-std='+settings['CLANG_CXX_LANGUAGE_STANDARD'], '-fvisibility-inlines-hidden',
                    '-fno-exceptions', '-fno-rtti', *flags, src, '-o', obj)
            else:
                raise ValueError(f'未知源文件类型 {src}')
            objects.append(obj)
        info = Path(tmp)/'info.c'
        info.write_text(f'''#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *, void *);
extern kern_return_t _stop(kmod_info_t *, void *);
__private_extern__ kern_return_t {product}_kern_start(kmod_info_t *, void *);
__private_extern__ kern_return_t {product}_kern_stop(kmod_info_t *, void *);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL({identifier}, "{version}", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = {product}_kern_start;
__private_extern__ kmod_stop_func_t *_antimain = {product}_kern_stop;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
''')
        run('clang', '-c', '-std='+settings['GCC_C_LANGUAGE_STANDARD'], *flags, info, '-o', info.with_suffix('.o'))
        binary = Path(tmp)/product
        run('clang++', *target, '-mkernel', '-fapple-kext', '-nostdlib', '-static', '-Wl,-kext,-dead_strip',
            f'-L{args.sdk}/Library/x86_64', *objects, info.with_suffix('.o'), '-lkmod', '-o', binary)
        run('strip', '-x', binary)
        plist = (ROOT / settings['INFOPLIST_FILE']).read_text()
        for key, value in [('EXECUTABLE_NAME', product), ('PRODUCT_NAME', product), ('PRODUCT_NAME:rfc1034identifier', product),
                           ('PRODUCT_BUNDLE_IDENTIFIER', identifier), ('MODULE_VERSION', version)]:
            plist = plist.replace(f'$({key})', value)
        if '$(' in plist:
            raise ValueError('Info.plist 仍有未解析的变量')
        plistlib.loads(plist.encode())
        contents = BUILD / f'{product}.kext/Contents'
        (contents/'MacOS').mkdir(parents=True, exist_ok=True)
        (contents/'Info.plist').write_text(plist)
        binary.replace(contents/'MacOS'/product)
        run('codesign', '--force', '--sign', '-', contents.parent)
        run('codesign', '--verify', contents.parent)
        print(f'Built {contents.parent} ({len(files)} sources)')


if __name__ == '__main__':
    main()
