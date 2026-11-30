"""从已核验的 OpenGL 初始化函数和页面生成拓扑数据。"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import plistlib
import struct

from metal_cache import array, macho
from display_devices import supported_devices

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/opengl'
DRIVER = 'System/Library/Extensions/AMDRadeonX5000GLDriver.bundle/Contents/MacOS/AMDRadeonX5000GLDriver'
PAGE_HASHES = {23: 'fd867140ac07edfcabeeba58baf702195befb82a6a78b8d6a19bcfc5aab9754a', 24: '94fca357fefd7de0508910c0d9c42e9a1a771760b05242ec543cbf1b775e5af9', 25: '8871af2e3a830368d848c68e5f588ee73cbb331601b9441547806ca517f81610'}
PATCH_OFFSET = 0x10f
PATCH_SIZE = 281


def payload(address, constants, device, label):
    source = (ROOT / 'NootedRed/MetalTopologyPayload.s').read_text()
    settings = ('.set topologyPacked, 1\n'
                f'.set topologyDevice, {device:#x}\n'
                f'.set topologyVector0, {constants[0] - address:#x}\n'
                f'.set topologyVector1, {constants[1] - address:#x}\n')
    source = settings + source
    asm, obj = WORK / f'{label}.s', WORK / f'{label}.o'
    asm.write_text(source)
    subprocess.run(['clang', '-c', str(asm), '-o', str(obj)], check=True, timeout=60)
    data = obj.read_bytes()
    _, sections, _ = macho(lambda a, n: data[a:a+n], 0)
    text = next(s for s in sections if s[0] == '__text')
    return data[text[3]:text[3]+text[2]]


def generate(verify_local=False):
    WORK.mkdir(parents=True, exist_ok=True)
    fixture = json.loads((ROOT / 'tools/fixtures/opengl-compat.json').read_text())
    header = ('// 由 tools/build_opengl_patch.py 生成，不手工编辑。\n'
              '// Driver bytes: Copyright Apple Inc. and Advanced Micro Devices, Inc.\n'
              '#pragma once\n#include <IOKit/IOTypes.h>\n#include <UserCacheResolver.hpp>\nnamespace UserOpenGLData {\n'
              'struct Page { const UInt8* original; const UInt8* patched; UInt32 offset, size; };\n'
              'struct Patch { UInt64 offset; const UInt8* original; const UInt8* patched; UInt32 size; };\n'
              'struct Resolver { UserCacheResolver::Function functions[1]; UserCacheResolver::Location locations[1]; };\n'
              'struct Device { UInt32 major, deviceID; const Page* pages; const Resolver* resolver; const Patch* patches; };\n')
    devices, reports, verified = [], [], []
    for profile in fixture['profiles']:
        major = profile['major']
        page = bytes.fromhex(profile['pages'][0]['bytes'])
        assert hashlib.sha256(page).hexdigest() == PAGE_HASHES[major]
        hw = profile['hw']
        native = bytes.fromhex(hw['native'])
        page_offset = hw['tailOffset'] - (0x128 - PATCH_OFFSET)
        assert hashlib.sha256(native).hexdigest() == hw['sha256']
        assert page[page_offset:page_offset+PATCH_SIZE] == native[PATCH_OFFSET:]
        root = Path('/Volumes/Macintosh SSD') if major == 24 else Path('/')
        path = root / DRIVER
        if verify_local and major in (24, 25) and path.is_file():
            local = path.read_bytes()
            page_address = hw['address'] + PATCH_OFFSET - page_offset
            assert local[page_address:page_address+4096] == page
            assert local[hw['address']:hw['address']+len(native)] == native
            system = plistlib.loads((root / 'System/Library/CoreServices/SystemVersion.plist').read_bytes())
            verified.append({'path': str(path), 'version': system['ProductVersion'], 'build': system['ProductBuildVersion'],
                             'driverSHA256': hashlib.sha256(local).hexdigest(),
                             'pages': {hex(page_address): PAGE_HASHES[major]}})
        header += array(f'Page{major}_0', page) + array(f'NativeHw{major}', native)
        for device in supported_devices():
            label = f'OS{major}PCI{device:04X}'
            fixed = payload(hw['address'] + PATCH_OFFSET, hw['constants'], device, label + 'Hw')
            assert len(fixed) == PATCH_SIZE
            header += array(label+'Hw', fixed)
            header += f'inline constexpr Page {label}[] = {{\n'
            header += f'    {{Page{major}_0, {label}Hw, {page_offset}, {PATCH_SIZE}}}\n}};\n'
            header += f'inline constexpr Patch {label}Patches[] = {{\n'
            header += f'    {{0x{hw["address"]+PATCH_OFFSET:X}, Page{major}_0+{page_offset}, {label}Hw, {PATCH_SIZE}}}\n}};\n'
            devices.append(f'    {{{major}, 0x{device:X}, {label}, &Resolver{major}, {label}Patches}}')
            reports.append({'major': major, 'deviceID': device, 'hw': {**hw, 'tailOffset': page_offset, 'patched': fixed.hex()}})
        for variant, code in [('Original', native), ('Patched', native[:PATCH_OFFSET]+fixed)]:
            offsets = [i+4 for i in range(len(code)-7) if code.startswith(bytes.fromhex('c5f82805'), i)]
            expected = hw['constants'] if variant == 'Patched' else [hw['constants'][0], *([hw['constants'][1]] * 2)]
            assert len(offsets) == len(expected)
            header += f'inline constexpr UserCacheResolver::Reference {variant}HwRefs{major}[] = {{\n'
            for offset, reference in zip(offsets, expected):
                target = hw['address'] + offset + 4 + struct.unpack_from('<i', code, offset)[0]
                assert target == reference
                header += f'    {{{offset}, 0, 0x{target:X}, 0}},\n'
            header += '};\n'
        header += f'inline constexpr Resolver Resolver{major} = {{{{\n'
        header += f'    {{0, 0x{hw["address"]:X}, NativeHw{major}, {len(native)}, OriginalHwRefs{major}, 3, PatchedHwRefs{major}, 2}},\n'
        header += f'}}, {{{{0, 0x{PATCH_OFFSET:X}}}}}}};\n'
    header += 'inline constexpr Device Devices[] = {\n'+',\n'.join(devices)+'\n};\n'
    header += ('inline const Device* findDevice(UInt32 major, UInt32 deviceID) {\n'
               '    for (const auto& e : Devices) { if (e.major == major && e.deviceID == deviceID) { return &e; } }\n'
               '    return nullptr;\n}\n}\n')
    (WORK / 'patches.json').write_text(json.dumps(reports, indent=2)+'\n')
    if verify_local:
        if not verified:
            raise ValueError('没有可核验的 OpenGL 参考文件')
        (WORK / 'verified-pages.json').write_text(json.dumps(verified, indent=2)+'\n')
    return header


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--verify-local', action='store_true')
    args = parser.parse_args()
    header = generate(args.verify_local)
    out = ROOT / 'NootedRed/UserOpenGLData.hpp'
    if args.check:
        assert out.read_text() == header, 'OpenGL 数据不可复现'
    else:
        out.write_text(header)
    print('PASS OpenGL data:', len(header), 'bytes; 3 systems, 6 APU identities; local verification:', args.verify_local)
