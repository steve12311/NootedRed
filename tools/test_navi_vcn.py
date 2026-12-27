"""验证 VCN3 复位与回放。--native DARWIN ROOT 额外校验指定系统的三个驱动映像。"""
import argparse
from pathlib import Path
import re
import struct
import subprocess

from kext_binary import driver
from radeon_image_fixture import prepare
from test_vcn_recovery import image

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vcn/navi'


def fixture(major, root):
    names, _, read = image(driver('AMDRadeonX6000', root))
    source = '\n'.join((ROOT / 'NootedRed' / path).read_text()
                       for path in ('Navi/NaviVCN.cpp', 'VCNRecoveryABI.hpp'))
    symbols = set(re.findall(r'"(__Z\w+)"', re.sub(r'"\s+"', "", source)))
    code = ['{', 'cursor = 0; patcher.symbols.clear(); memset(memory, 0, sizeof(memory));']

    def add(name, data):
        code.append(f'add("{name}", {{{",".join(map(str, data))}}});')

    def link(table, offset, name):
        code.append(f'link("{table}", {offset}, "{name}");')

    # 仅重定位测试中读取的槽位和构造调用，原驱动的指令与槽位归属由测试前置检查核对。
    by_address = {names[n]: n for n in symbols if n.startswith('__ZN')}
    ctor = '__ZN30AMDRadeonX6000_AMDVCN3HWEngineC1Ev'
    for name in sorted(symbols):
        addr = names[name]
        if name.startswith('__ZTV'):
            add(name, b'')
            for off in range(0, 0x400, 8):
                target, = struct.unpack('<Q', read(addr + 16 + off, 8))
                if not target and off >= 0x370:
                    break
                if not target:
                    continue
                target &= 0xFFFFFFFFFFFF
                if target in by_address:
                    link(name, off, by_address[target])
                elif off == 0x120 and name.endswith('Channel'):
                    add('getter' + name, read(target, 9))
                    link(name, off, 'getter' + name)
        elif name.endswith('10gMetaClassE'):
            add(name, struct.pack('<I', 0x600))
        else:
            data = read(addr, 0x400)
            add(name, data)
            if name.endswith('17allocateHWEnginesEv'):
                for i in range(len(data) - 4):
                    if data[i] == 0xE8 and addr + i + 5 + struct.unpack_from('<i', data, i + 1)[0] == names[ctor]:
                        code.append(f'relocate("{name}", {i}, "{ctor}");')
    for lib, base in [('6800', 0x6A0), ('6810', 0x6A8)]:
        name = f'AMDRadeonX{lib}HWLibs'
        path = root / f'System/Library/Extensions/AMDRadeonX6000HWServices.kext/Contents/PlugIns/{name}.kext/Contents/MacOS/{name}'
        names, data, read = image(path if path.exists() else driver(name, root))
        add(lib, b'')
        for i, method in enumerate(('16queryCommandInfo', '12buildCommand', '11submitFrame')):
            offset = 0x90 + 8 * i
            if '__ZTV14AmdTtlServices' in names:
                symbol, = [n for n in names if 'AmdTtlServices' + method in n]
                addr, = struct.unpack('<Q', read(names['__ZTV14AmdTtlServices'] + 16 + offset, 8))
                assert addr & 0xFFFFFFFFFFFF == names[symbol]
                snippet = read(names[symbol], 0x140)
            else:
                assert major == 23
                sig = bytes.fromhex(['ff93', '488b83', '498b86'][i]) + struct.pack('<I', base + 8*i)
                sig += bytes.fromhex(['85c0741affc8b9bc0200e0', '4885c0747189f189d2', '4885c0743089f689d2'][i])
                assert data.count(sig) == 1
                pos = data.index(sig)
                start = data.rindex(bytes.fromhex('554889e5'), pos - 0x200, pos)
                snippet = data[start:start + 0x200]
            add(lib + method, snippet)
            link(lib, offset, lib + method)
    return '\n'.join(code + [f'native({major});', '}'])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--native', action='append', nargs=2, metavar=('DARWIN', 'ROOT'), default=[])
    args = parser.parse_args()
    stubs = WORK / 'stubs'
    for name in ['Headers/kern_patcher.hpp', 'Headers/kern_util.hpp', 'IOKit/IOTypes.h', 'kern/clock.h',
                 'mach/mach_time.h', 'libkern/libkern.h', 'libkern/c++/OSMetaClass.h', 'GPUContext.hpp',
                 'PenguinWizardry/KernelVersion.hpp']:
        (stubs / name).parent.mkdir(parents=True, exist_ok=True)
        (stubs / name).write_text('#pragma once\n')
    tests = '\n'.join(fixture(int(major), Path(root)) for major, root in args.native)
    base = (ROOT / 'tools/fixtures/vcn-recovery.cpp.in').read_text()
    source = base[:base.index('#include <MMHub.hpp>')]
    source += (ROOT / 'tools/fixtures/navi-vcn.cpp.in').read_text().replace(
        'IMAGE_HELPERS', base[base.index('alignas(8) UInt8 memory'):base.index('void native(')])
    cpp = WORK / 'test.cpp'
    cpp.write_text(prepare(stubs, source.replace('NATIVE_TESTS', tests)))
    exe = WORK / 'test'
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I'+str(stubs), '-I'+str(ROOT/'NootedRed'),
                    str(cpp), '-o', str(exe)], check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == '__main__':
    main()
