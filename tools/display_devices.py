from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def asic_profiles():
    source = (ROOT / 'NootedRed/ASICProfile.hpp').read_text()
    body = source.split('Hardware Devices[] = {', 1)[1].split('};', 1)[0]
    return [(int(device, 16), generation, int(family)) for device, generation, family in re.findall(
        r'\{(0x[0-9A-Fa-f]+),\s*Family::\w+,\s*VideoIP::(VCN1|VCN22),\s*(\d+),', body)]


def supported_devices():
    devices = sorted(device for device, _, _ in asic_profiles())
    devices.remove(0x1638)
    return [0x1638, *devices]
