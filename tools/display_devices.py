from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]

def supported_devices():
    # 复用 NRed 自己接受的 APU PCI ID，拒绝把修复推广到多 SE Vega 独显。
    source = (ROOT / 'NootedRed/NRed.cpp').read_text()
    start = source.index('switch (this->deviceID)')
    end = source.index('default: PANIC', start)
    devices = [int(value, 16) for value in re.findall(r'case (0x[0-9A-Fa-f]+):', source[start:end])]
    if not devices or len(devices) != len(set(devices)) or 0x1638 not in devices:
        raise ValueError('NRed PCI 分类未核实')
    return [0x1638] + sorted(set(devices) - {0x1638})
