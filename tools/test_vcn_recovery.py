"""用模拟队列验证恢复路径，可选用本机或 KDK 的三个驱动核对实际 ABI。"""
import argparse
from pathlib import Path
import struct
import subprocess

from audit_video_driver import disk_image
from kext_binary import driver
from radeon_image_fixture import prepare

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vcn/recovery'


def image(path):
    with path.open('rb') as binary:
        thin_x86 = binary.read(4) == bytes.fromhex('cffaedfe')
    if not thin_x86:
        WORK.mkdir(parents=True, exist_ok=True)
        thin = WORK / path.name
        subprocess.run(['lipo', str(path), '-thin', 'x86_64', '-output', str(thin)], check=True, timeout=60)
        path = thin
    symbols = subprocess.check_output(['nm', '-n', str(path)], text=True, timeout=60)
    names = {f[2]: int(f[0], 16) for line in symbols.splitlines() if len(f := line.split()) == 3}
    return names, *disk_image(path)


def fixture(major, root):
    libs = root / ('System/Library/Extensions/AMDRadeonX5000HWServices.kext/Contents/PlugIns/'
                   'AMDRadeonX5000HWLibs.kext/Contents/MacOS/AMDRadeonX5000HWLibs')
    sources = [driver('AMDRadeonX5000', root), driver('AMDRadeonX6000', root),
               libs if libs.exists() else driver('AMDRadeonX5000HWLibs', root)]
    snippets = []

    def add(name, code):
        snippets.append(f'add("{name}", {{{",".join(map(str, code))}}});')

    # 在测试映像中重定位槽位，保留原始实现代码。每个槽位先与文件内的目标身份比对。
    for path, methods, tables in [
        (sources[0], ['VMM22programAndInvalidate', 'GFX9SDMAChannel27initializeVMInvalidate',
                      'GFX9VMM14getVMFaultInfo', 'GFX9VMM12clearVMFault',
                      'AMDAccelChannel13replayBuffers'],
         {'32AMDRadeonX5000_AMDVega10Hardware': {0x2E8: None}}),
        (sources[1], ['AMDHWEngine5resetE18', 'AMDVCNHWEngine24enableTimestamp', 'AMDVCNHWEngine9stopQueue',
                      'AMDVCNHWEngine21setSuspendResumeState',
                      'VCN2HWEngine12initHardware', 'VCN2HWEngine15releaseHardware', 'VCN2HWEngine4freeEv',
                      'AMDHWChannel4initEiP30', *[f'VCN2{c}Channel{m}' for c in ('Dec', 'Enc') for m in
                      ('27commitIndirect', '36initializeIndirect', '12generateNOPs')]],
         {'30AMDRadeonX6000_AMDVCN2HWEngine': {0x90: 'VCN2HWEngine4freeEv', 0x1E8: 'AMDHWEngine5resetE18',
                                                   0x280: 'AMDVCNHWEngine21setSuspendResumeState',
                                                   0x2A8: 'AMDVCNHWEngine24enableTimestamp',
                                                   0x2D0: 'VCN2HWEngine12initHardware', 0x2D8: 'VCN2HWEngine15releaseHardware'},
          '32AMDRadeonX6000_AMDVCN2DecChannel': {0x2F8: 'VCN2DecChannel27commitIndirect'},
          '32AMDRadeonX6000_AMDVCN2EncChannel': {0x2F8: 'VCN2EncChannel27commitIndirect'},
          '35AMDRadeonX6000_AMDVCN2EncLLQChannel': {0x2F8: 'VCN2EncChannel27commitIndirect'}}),
    ]:
        names, _, read = image(path)
        selected = {}
        for method in methods:
            name, = [n for n in names if method in n]
            selected[method] = name
            length = {'GFX9SDMAChannel27initializeVMInvalidate': 0x4C0,
                      'AMDVCNHWEngine21setSuspendResumeState': 0x500,
                      'AMDAccelChannel13replayBuffers': 0x400}.get(method, 0x1B0)
            add(name, read(names[name], length))
        for suffix, slots in tables.items():
            table = '__ZTV' + suffix
            add(table, b'')
            if suffix.endswith('Channel'):
                meta = '__ZN' + suffix + '10gMetaClassE'
                assert meta in names
                add(meta, struct.pack('<I', 0x180))
            for offset, method in slots.items():
                target = struct.unpack('<Q', read(names[table] + 16 + offset, 8))[0] & 0xFFFFFFFFFFFF
                if method is None:
                    add('getter', read(target, 13))
                else:
                    assert target == names[selected[method]]
                snippets.append(f'link("{table}",{offset},"{selected[method] if method else "getter"}");')

    names, data, read = image(sources[2])
    for i, method in enumerate(('16queryCommandInfo', '12buildCommand', '11submitFrame')):
        if '__ZTV14AmdTtlServices' in names:
            name, = [n for n in names if 'AmdTtlServices' + method in n]
            addr = struct.unpack('<Q', read(names['__ZTV14AmdTtlServices'] + 16 + 0x90 + i*8, 8))[0]
            assert addr & 0xFFFFFFFFFFFF == names[name]
            code = read(names[name], 0x140)
        else:
            assert major == 23
            signature = bytes.fromhex(['ff93a806000085c0741affc8b9bc0200e0', '488b83b00600004885c0747189f189d2',
                                       '498b86b80600004885c0743089f689d2'][i])
            assert data.count(signature) == 1
            start = data.index(signature) - [0x10F, 0x6F, 0x21][i]
            code = data[start:start + 0x140]
        add(method, code)
        snippets.append(f'link("ttl",{0x90 + i*8},"{method}");')
    return '{\n' + '\n'.join(snippets) + f'\nnative({major});\n}}'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--native', action='append', nargs=2, metavar=('DARWIN', 'ROOT'), default=[])
    args = parser.parse_args()
    stubs = WORK / 'stubs'
    for name in ['Headers/kern_patcher.hpp', 'Headers/kern_mach.hpp', 'Headers/kern_util.hpp',
                 'IOKit/IOTypes.h', 'kern/clock.h', 'mach/mach_time.h', 'libkern/libkern.h', 'libkern/c++/OSMetaClass.h', 'NRed.hpp', 'PenguinWizardry/KernelVersion.hpp']:
        (stubs / name).parent.mkdir(parents=True, exist_ok=True)
        (stubs / name).write_text('#pragma once\n')
    tests = '\n'.join(fixture(int(major), Path(root)) for major, root in args.native)
    cpp = WORK / 'test.cpp'
    cpp.write_text(prepare(stubs, (ROOT / 'tools/fixtures/vcn-recovery.cpp.in').read_text()).replace('NATIVE_TESTS', tests))
    exe = WORK / 'test'
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I'+str(stubs), '-I'+str(ROOT/'NootedRed'),
                    str(cpp), '-o', str(exe)], check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == '__main__':
    main()
