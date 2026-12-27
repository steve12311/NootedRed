"""离线运行音频模块，可选核对 KDK 或本机 KC 的 framebuffer 和 AppleGFXHDA。"""
import argparse
from pathlib import Path
import struct
import subprocess

import kext_binary
from radeon_image_fixture import prepare

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/audio'


def sample(root, name):
    if name != 'AppleGFXHDA':
        return kext_binary.driver(name, root)
    path = root / f'System/Library/Extensions/{name}.kext/Contents/MacOS/{name}'
    if path.exists():
        return path
    for kc in kext_binary.COLLECTIONS:
        source = root / kc.relative_to('/')
        if source.exists() and kext_binary._extract(source, 'com.apple.driver.AppleGFXHDA', WORK / name):
            return WORK / name
    raise FileNotFoundError(path)


def fixture(path, output):
    data = path.read_bytes()
    segments = {}
    for cmd, off, _ in kext_binary._commands(data, 0):
        if cmd == 0x19:
            name = data[off+8:off+24].rstrip(b'\0')
            if name != b'__LINKEDIT':
                segments[name] = struct.unpack_from('<QQQQ', data, off+24)
    base = segments[b'__TEXT'][0]
    image = bytearray(max(addr+size for addr, size, _, _ in segments.values()) - base)
    for addr, _, offset, size in segments.values():
        image[addr-base:addr-base+size] = data[offset:offset+size]
    output.write_bytes(image)
    symbols = subprocess.check_output(['nm', '-n', str(path)], text=True, timeout=60)
    names = [(a[2], int(a[0], 16)-base) for line in symbols.splitlines()
             if len(a := line.split()) == 3 and 0 <= int(a[0], 16)-base < len(image)]
    output.with_suffix('.symbols').write_text(f'{base}\n' + ''.join(f'{k} {v}\n' for k, v in names))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--native', type=Path, action='append', default=[], metavar='ROOT')
    parser.add_argument('--sequoia-wake', type=Path, metavar='ROOT', help='核验 macOS 15 的 HDMI 唤醒回调')
    args = parser.parse_args()
    stubs = WORK / 'stubs'
    for name in ['kern/thread_call.h', 'IOKit/graphics/IOFramebuffer.h', 'kern/clock.h', 'Headers/kern_util.hpp', 'IOKit/IOLocks.h',
                 'NRed.hpp', 'libkern/c++/OSData.h', 'libkern/c++/OSNumber.h']:
        (stubs / name).parent.mkdir(parents=True, exist_ok=True)
        (stubs / name).write_text('#pragma once\n')
    files = []
    for i, root in enumerate(args.native):
        for name in ['AMDRadeonX6000Framebuffer', 'AppleGFXHDA']:
            output = WORK / f'{i}-{name}'
            fixture(sample(root, name), output)
            files.append(str(output))
    if args.sequoia_wake:
        output = WORK / 'wake-framebuffer'
        fixture(sample(args.sequoia_wake, 'AMDRadeonX6000Framebuffer'), output)
        hda = WORK / 'wake-hda'
        fixture(sample(args.sequoia_wake, 'AppleGFXHDA'), hda)
        files.extend(['--sequoia-wake', str(output), str(hda)])
    test = WORK / 'test.cpp'
    test.write_text(prepare(stubs, (ROOT / 'tools/fixtures/audio.cpp.in').read_text()))
    exe = WORK / 'test'
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I'+str(stubs), '-I'+str(ROOT/'NootedRed'),
                    str(test), '-o', str(exe)], check=True, timeout=60)
    subprocess.run([str(exe), *files], check=True, timeout=60)


if __name__ == '__main__':
    main()
