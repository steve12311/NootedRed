"""以宿主 IOKit 模型执行完整 EC 服务和生产显卡回调，不访问本机硬件。"""
from pathlib import Path
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[1]


def extract(source, name):
    start = source.index(name)
    opening = source.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


def without_includes(source):
    return '\n'.join(line for line in source.splitlines()
                     if not line.startswith(('#include', '#pragma once')))


def main():
    fixture = (ROOT / 'tools/fixtures/ec-backlight-service.cpp.in').read_text()
    backlight = (ROOT / 'NootedRed/Backlight.cpp').read_text()
    headers = ('BacklightRamp.hpp', 'ECBacklight.hpp')
    source = fixture.replace('SERVICE_HEADER', '\n'.join(without_includes((ROOT / 'NootedRed' / name).read_text())
                                                       for name in headers))
    source = source.replace('SERVICE_SOURCE', without_includes((ROOT / 'NootedRed/ECBacklight.cpp').read_text()))
    link_headers = ('GPUDriversAMD/DC/DPCD.hpp', 'GPUDriversAMD/DC/SignalTypes.hpp', 'PenguinWizardry/ObjectField.hpp')
    source = source.replace('LINK_HEADERS', '\n'.join(without_includes((ROOT / 'NootedRed' / name).read_text())
                                                    for name in link_headers))
    common = ('Backlight::Backlight()', 'void* Backlight::wrapLinkCreate(', 'bool Backlight::enabled(', 'UInt32 Backlight::savedLevel(', 'UInt64 Backlight::currentRequest(',
              'UInt32 Backlight::scale(', 'bool Backlight::setDisplayReady(', 'static IOService* getInternalFramebuffer(')
    binding = backlight[backlight.index('struct PanelBinding'):
                        backlight.index('bool Backlight::OnAppleBacklightDisplayLoad(')]
    source = source.replace('COMMON_CALLBACKS', binding + '\n' + '\n'.join(extract(backlight, name) for name in common))
    source = source.replace('SET_CALLBACK', extract(backlight, 'IOReturn Backlight::wrapSetAttributeForConnection('))
    source = source.replace('GET_CALLBACK', extract(backlight, 'IOReturn Backlight::wrapGetAttributeForConnection('))
    source = source.replace('DISPLAY_CALLBACK', extract(backlight, 'bool Backlight::OnAppleBacklightDisplayLoad('))
    panel_data = extract(backlight, 'struct ApplePanelData') + ';\n'
    panel_data += extract(backlight, 'static ApplePanelData appleBacklightData') + ';'
    source = source.replace('PANEL_DATA', panel_data)
    source = source.replace('MCCS_CALLBACK', backlight[backlight.index('IOReturn Backlight::wrapGetAttribute('):
                                                       backlight.index('static OSCollection* copyApplePanelsWithCurve(')])
    panel_callback = extract(backlight, 'static OSCollection* copyApplePanelsWithCurve(') + '\n'
    panel_callback += extract(backlight, 'bool Backlight::wrapApplePanelSetDisplay(')
    source = source.replace('PANEL_CALLBACK', panel_callback)
    patcher = ROOT / 'NootedRed/PenguinWizardry/PatcherPlus'
    route_request = extract(patcher.with_suffix('.hpp').read_text(), 'struct PatternRouteRequest')
    route = extract(patcher.with_suffix('.cpp').read_text(), 'bool PenguinWizardry::PatternRouteRequest::route(')
    source = source.replace('ROUTE_REQUEST', 'namespace PenguinWizardry { ' + route_request + '; }\n' + route)
    route_patterns = '\n'.join(extract(backlight, 'static const UInt8 ' + name) + ';' for name in
                               ('kApplePanelSetDisplayPattern', 'kApplePanelSetDisplayMask'))
    source = source.replace('ROUTE_PATTERNS', route_patterns)
    with tempfile.TemporaryDirectory(prefix='nred-ec-service-') as work:
        cpp, exe = Path(work) / 'test.cpp', Path(work) / 'test'
        cpp.write_text(source)
        sanitizer = 'thread' if '--thread-sanitizer' in sys.argv else 'address,undefined'
        subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                        f'-fsanitize={sanitizer}', str(cpp), '-o', str(exe)], check=True, timeout=60)
        for darwin in range(19, 26):
            subprocess.run([str(exe), '--hotkey', str(darwin)], check=True, timeout=60)
        for mode in ('--early-acpi', '--no-apu', '--boot-range', '--failed-write', '--auto-ec', '--manual-amd',
                     '--boe-curve', '--no-guid', '--native-source', '--zero-range'):
            subprocess.run([str(exe), mode], check=True, timeout=60)
        subprocess.run([str(exe)], check=True, timeout=60)
        subprocess.run([str(exe), '--mccs-panel'], check=True, timeout=60)
        subprocess.run([str(exe), '--restore'], check=True, timeout=60)
        subprocess.run([str(exe), '--early-key'], check=True, timeout=60)


if __name__ == '__main__':
    main()
